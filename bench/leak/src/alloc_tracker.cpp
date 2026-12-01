#include "alloc_tracker.h"

#include <windows.h>
#include <dbghelp.h>

#include <atomic>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <malloc.h>
#include <new>

// ---------------------------------------------------------------------------
// 设计要点
// ---------------------------------------------------------------------------
// * 不使用 STL 容器 / std::string / iostream：追踪器本身不能通过 operator new
//   分配，否则会递归。
// * 头文件里的 Block 通过侵入式双向链表串起来；free 是 O(1)。
// * 计数器用 std::atomic（常量初始化，不依赖 CRT 静态构造顺序）。
// * 调用栈只在需要时抓取（RtlCaptureStackBackTrace），按 hash 聚合到固定表。
// * 进程退出时 atexit 打印仍然存活的块；由于 atexit 注册发生在最早期，
//   它会在绝大多数静态析构之后执行。
// ---------------------------------------------------------------------------

namespace {

constexpr uint64_t kMagicHeap = 0x515456384C4B4248ull;   // "QTV8LKBH"
constexpr uint64_t kMagicAligned = 0x515456384C4B414Cull; // "QTV8LKAL"

constexpr size_t kStackFrames = 10;
constexpr size_t kStackTableSize = 16384;

struct alignas(16) Block {
  uint64_t magic;
  uint64_t seq;
  uint64_t size;
  uint64_t stack_hash;
  Block* prev;
  Block* next;
  void* raw;  // 对齐分配时的原始指针（_aligned_malloc 返回值）
};

struct StackEntry {
  uint64_t hash;
  uint16_t frame_count;
  void* frames[kStackFrames];
};

SRWLOCK g_lock = SRWLOCK_INIT;
Block* g_head = nullptr;

std::atomic<uint64_t> g_seq{1};
std::atomic<uint64_t> g_live_blocks{0};
std::atomic<uint64_t> g_live_bytes{0};
std::atomic<uint64_t> g_total_allocs{0};
std::atomic<uint64_t> g_total_frees{0};
std::atomic<bool> g_capture_stacks{false};
std::atomic<bool> g_atexit_registered{false};
std::atomic<bool> g_dumping{false};
std::atomic<uint64_t> g_exit_baseline{0};

StackEntry g_stacks[kStackTableSize]{};

uint64_t HashFrames(const void* const* frames, unsigned count) {
  uint64_t hash = 1469598103934665603ull;
  for (unsigned i = 0; i < count; ++i) {
    uint64_t value = reinterpret_cast<uint64_t>(frames[i]);
    for (int byte = 0; byte < 8; ++byte) {
      hash ^= (value >> (byte * 8)) & 0xFF;
      hash *= 1099511628211ull;
    }
  }
  return hash == 0 ? 1 : hash;
}

// 把调用栈登记到固定表（开放寻址）。表满时只保留 hash，不影响计数。
uint64_t CaptureStack() {
  if (!g_capture_stacks.load(std::memory_order_relaxed)) {
    return 0;
  }
  void* frames[kStackFrames]{};
  const unsigned count = RtlCaptureStackBackTrace(
      2, static_cast<DWORD>(kStackFrames), frames, nullptr);
  if (count == 0) {
    return 0;
  }
  const uint64_t hash = HashFrames(frames, count);
  const size_t start = static_cast<size_t>(hash) & (kStackTableSize - 1);
  for (size_t probe = 0; probe < 64; ++probe) {
    StackEntry& entry = g_stacks[(start + probe) & (kStackTableSize - 1)];
    if (entry.hash == hash) {
      return hash;
    }
    if (entry.hash == 0) {
      entry.hash = hash;
      entry.frame_count = static_cast<uint16_t>(count);
      for (unsigned i = 0; i < count; ++i) {
        entry.frames[i] = frames[i];
      }
      return hash;
    }
  }
  return hash;
}

void LinkBlock(Block* block) {
  AcquireSRWLockExclusive(&g_lock);
  block->prev = nullptr;
  block->next = g_head;
  if (g_head != nullptr) {
    g_head->prev = block;
  }
  g_head = block;
  ReleaseSRWLockExclusive(&g_lock);
}

void UnlinkBlock(Block* block) {
  AcquireSRWLockExclusive(&g_lock);
  if (block->prev != nullptr) {
    block->prev->next = block->next;
  } else if (g_head == block) {
    g_head = block->next;
  }
  if (block->next != nullptr) {
    block->next->prev = block->prev;
  }
  ReleaseSRWLockExclusive(&g_lock);
}

void* Allocate(size_t size, size_t alignment) {
  const size_t bytes = size == 0 ? 1 : size;
  Block* block = nullptr;
  void* raw = nullptr;

  if (alignment <= alignof(Block)) {
    raw = HeapAlloc(GetProcessHeap(), 0, sizeof(Block) + bytes);
    if (raw == nullptr) {
      return nullptr;
    }
    block = static_cast<Block*>(raw);
    block->magic = kMagicHeap;
    block->raw = nullptr;
  } else {
    const size_t offset =
        alignment > sizeof(Block) ? alignment : sizeof(Block);
    raw = _aligned_malloc(bytes + offset, alignment);
    if (raw == nullptr) {
      return nullptr;
    }
    auto* user = static_cast<unsigned char*>(raw) + offset;
    block = reinterpret_cast<Block*>(user) - 1;
    block->magic = kMagicAligned;
    block->raw = raw;
  }

  block->seq = g_seq.fetch_add(1, std::memory_order_relaxed);
  block->size = bytes;
  block->stack_hash = CaptureStack();

  LinkBlock(block);
  g_live_blocks.fetch_add(1, std::memory_order_relaxed);
  g_live_bytes.fetch_add(bytes, std::memory_order_relaxed);
  g_total_allocs.fetch_add(1, std::memory_order_relaxed);
  return block + 1;
}

void Deallocate(void* pointer) {
  if (pointer == nullptr) {
    return;
  }
  auto* block = static_cast<Block*>(pointer) - 1;
  const uint64_t magic = block->magic;
  if (magic == kMagicHeap) {
    UnlinkBlock(block);
    const size_t size = static_cast<size_t>(block->size);
    g_live_blocks.fetch_sub(1, std::memory_order_relaxed);
    g_live_bytes.fetch_sub(size, std::memory_order_relaxed);
    g_total_frees.fetch_add(1, std::memory_order_relaxed);
    block->magic = 0;
    HeapFree(GetProcessHeap(), 0, block);
    return;
  }
  if (magic == kMagicAligned) {
    UnlinkBlock(block);
    const size_t size = static_cast<size_t>(block->size);
    g_live_blocks.fetch_sub(1, std::memory_order_relaxed);
    g_live_bytes.fetch_sub(size, std::memory_order_relaxed);
    g_total_frees.fetch_add(1, std::memory_order_relaxed);
    void* raw = block->raw;
    block->magic = 0;
    _aligned_free(raw);
    return;
  }
  // 不是本追踪器分配的块：忽略（正常不会发生）。
}

// DbgHelp 符号化（只在 dump 时初始化一次）。
struct SymbolContext {
  bool ready{false};
  HANDLE process{nullptr};
};

SymbolContext& Symbols() {
  static SymbolContext context;
  if (!context.ready) {
    WCHAR exe_path[MAX_PATH]{};
    GetModuleFileNameW(nullptr, exe_path, MAX_PATH);
    WCHAR* last_slash = wcsrchr(exe_path, L'\\');
    if (last_slash != nullptr) {
      *last_slash = L'\0';
    }
    WCHAR search_path[4096]{};
    wcscpy_s(search_path, exe_path);
    wcscat_s(search_path, L";srv*C:\\symbols*https://msdl.microsoft.com/download/symbols");
    const wchar_t* env = _wgetenv(L"_NT_SYMBOL_PATH");
    if (env != nullptr && env[0] != L'\0') {
      wcscat_s(search_path, L";");
      wcscat_s(search_path, env);
    }
    SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES |
                  SYMOPT_FAIL_CRITICAL_ERRORS);
    context.process = GetCurrentProcess();
    // fInvadeProcess=TRUE：枚举已加载模块，SymFromAddr 才能按地址找到
    // 可执行文件自己的 PDB。
    context.ready = SymInitializeW(context.process, search_path, TRUE) == TRUE;
  }
  return context;
}

void PrintFrame(void* address) {
  SymbolContext& symbols = Symbols();
  if (!symbols.ready) {
    std::printf("    0x%p\n", address);
    return;
  }
  alignas(SYMBOL_INFOW) unsigned char storage[sizeof(SYMBOL_INFOW) + 512] = {};
  auto* symbol = reinterpret_cast<SYMBOL_INFOW*>(storage);
  symbol->SizeOfStruct = sizeof(SYMBOL_INFOW);
  symbol->MaxNameLen = 512;
  DWORD64 displacement = 0;
  if (SymFromAddrW(symbols.process, reinterpret_cast<DWORD64>(address),
                   &displacement, symbol)) {
    IMAGEHLP_LINEW64 line{};
    line.SizeOfStruct = sizeof(line);
    DWORD line_displacement = 0;
    const bool has_line =
        SymGetLineFromAddrW64(symbols.process,
                              reinterpret_cast<DWORD64>(address),
                              &line_displacement, &line) == TRUE;
    char module[256]{};
    IMAGEHLP_MODULEW64 module_info{};
    module_info.SizeOfStruct = sizeof(module_info);
    const char* module_name = "";
    if (SymGetModuleInfoW64(symbols.process,
                            reinterpret_cast<DWORD64>(address),
                            &module_info)) {
      WideCharToMultiByte(CP_UTF8, 0, module_info.ModuleName, -1, module, 256,
                          nullptr, nullptr);
      module_name = module;
    }
    std::printf("    %s!%ls+0x%llx", module_name, symbol->Name,
                static_cast<unsigned long long>(displacement));
    if (has_line) {
      std::printf("  (%ls:%lu)", line.FileName,
                  static_cast<unsigned long>(line.LineNumber));
    }
    std::printf("\n");
  } else {
    std::printf("    0x%p\n", address);
  }
}

void DumpAtExit() {
  if (g_dumping.exchange(true)) {
    return;
  }
  leak::PrintLeaksSince(g_exit_baseline.load(std::memory_order_relaxed), 40);
}

struct Agg {
  uint64_t hash;
  uint64_t blocks;
  uint64_t bytes;
};

}  // namespace

namespace leak {

void SetCaptureStacks(bool enable) {
  g_capture_stacks.store(enable, std::memory_order_release);
}

bool CaptureStacks() {
  return g_capture_stacks.load(std::memory_order_acquire);
}

Snapshot GetSnapshot() {
  Snapshot snapshot;
  snapshot.seq = g_seq.load(std::memory_order_relaxed);
  snapshot.live_blocks = g_live_blocks.load(std::memory_order_relaxed);
  snapshot.live_bytes = g_live_bytes.load(std::memory_order_relaxed);
  snapshot.total_allocs = g_total_allocs.load(std::memory_order_relaxed);
  snapshot.total_frees = g_total_frees.load(std::memory_order_relaxed);
  return snapshot;
}

void PrintLeaksSince(uint64_t baseline_seq, int top_n) {
  constexpr size_t kMaxAgg = 8192;
  static Agg aggregates[kMaxAgg];
  size_t aggregate_count = 0;

  AcquireSRWLockExclusive(&g_lock);
  for (Block* block = g_head; block != nullptr; block = block->next) {
    if (block->seq <= baseline_seq) {
      continue;
    }
    const uint64_t hash = block->stack_hash;
    size_t index = 0;
    for (; index < aggregate_count; ++index) {
      if (aggregates[index].hash == hash) {
        break;
      }
    }
    if (index == aggregate_count) {
      if (aggregate_count == kMaxAgg) {
        continue;
      }
      aggregates[index] = Agg{hash, 0, 0};
      ++aggregate_count;
    }
    aggregates[index].blocks += 1;
    aggregates[index].bytes += block->size;
  }
  ReleaseSRWLockExclusive(&g_lock);

  uint64_t total_blocks = 0;
  uint64_t total_bytes = 0;
  for (size_t i = 0; i < aggregate_count; ++i) {
    total_blocks += aggregates[i].blocks;
    total_bytes += aggregates[i].bytes;
  }
  std::printf(
      "=== live allocations after baseline: blocks=%llu bytes=%llu "
      "(%.2f MiB) ===\n",
      static_cast<unsigned long long>(total_blocks),
      static_cast<unsigned long long>(total_bytes),
      static_cast<double>(total_bytes) / (1024.0 * 1024.0));

  if (top_n <= 0) {
    return;
  }
  const int count = top_n < static_cast<int>(aggregate_count)
                        ? top_n
                        : static_cast<int>(aggregate_count);
  for (int rank = 0; rank < count; ++rank) {
    size_t best = 0;
    for (size_t i = 1; i < aggregate_count; ++i) {
      if (aggregates[i].bytes > aggregates[best].bytes) {
        best = i;
      }
    }
    if (aggregates[best].blocks == 0) {
      break;
    }
    const Agg selected = aggregates[best];
    aggregates[best].bytes = 0;
    aggregates[best].blocks = 0;
    std::printf("[%d] blocks=%llu bytes=%llu hash=0x%llx\n", rank + 1,
                static_cast<unsigned long long>(selected.blocks),
                static_cast<unsigned long long>(selected.bytes),
                static_cast<unsigned long long>(selected.hash));
    if (selected.hash == 0) {
      std::printf("    (stack capture disabled)\n");
      continue;
    }
    const size_t start =
        static_cast<size_t>(selected.hash) & (kStackTableSize - 1);
    for (size_t probe = 0; probe < 64; ++probe) {
      const StackEntry& entry =
          g_stacks[(start + probe) & (kStackTableSize - 1)];
      if (entry.hash == selected.hash) {
        for (uint16_t frame = 0; frame < entry.frame_count; ++frame) {
          PrintFrame(entry.frames[frame]);
        }
        break;
      }
      if (entry.hash == 0) {
        break;
      }
    }
  }
}

void SetExitBaseline(uint64_t baseline_seq) {
  g_exit_baseline.store(baseline_seq, std::memory_order_release);
}

void PrintSummary(const char* tag, uint64_t baseline_seq) {
  static uint64_t previous_blocks = 0;
  static uint64_t previous_bytes = 0;
  const Snapshot snapshot = GetSnapshot();
  // 统计 baseline 之后仍然存活的块（与 PrintLeaksSince 口径一致）。
  uint64_t blocks = 0;
  uint64_t bytes = 0;
  AcquireSRWLockShared(&g_lock);
  for (Block* block = g_head; block != nullptr; block = block->next) {
    if (block->seq > baseline_seq) {
      blocks += 1;
      bytes += block->size;
    }
  }
  ReleaseSRWLockShared(&g_lock);
  const int64_t delta_blocks =
      static_cast<int64_t>(blocks) - static_cast<int64_t>(previous_blocks);
  const int64_t delta_bytes =
      static_cast<int64_t>(bytes) - static_cast<int64_t>(previous_bytes);
  previous_blocks = blocks;
  previous_bytes = bytes;
  std::printf(
      "  [%s] live_since_baseline: blocks=%llu bytes=%llu | delta: "
      "blocks=%+lld bytes=%+lld | total_live: blocks=%llu bytes=%llu\n",
      tag, static_cast<unsigned long long>(blocks),
      static_cast<unsigned long long>(bytes),
      static_cast<long long>(delta_blocks), static_cast<long long>(delta_bytes),
      static_cast<unsigned long long>(snapshot.live_blocks),
      static_cast<unsigned long long>(snapshot.live_bytes));
}

}  // namespace leak

// ---------------------------------------------------------------------------
// 全局 operator new/delete 替换
// ---------------------------------------------------------------------------
void* operator new(size_t size) {
  void* pointer = Allocate(size, alignof(Block));
  if (pointer == nullptr) {
    throw std::bad_alloc();
  }
  return pointer;
}

void* operator new[](size_t size) {
  return operator new(size);
}

void* operator new(size_t size, const std::nothrow_t&) noexcept {
  return Allocate(size, alignof(Block));
}

void* operator new[](size_t size, const std::nothrow_t&) noexcept {
  return Allocate(size, alignof(Block));
}

void* operator new(size_t size, std::align_val_t alignment) {
  void* pointer = Allocate(size, static_cast<size_t>(alignment));
  if (pointer == nullptr) {
    throw std::bad_alloc();
  }
  return pointer;
}

void* operator new[](size_t size, std::align_val_t alignment) {
  return operator new(size, alignment);
}

void* operator new(size_t size, std::align_val_t alignment,
                   const std::nothrow_t&) noexcept {
  return Allocate(size, static_cast<size_t>(alignment));
}

void* operator new[](size_t size, std::align_val_t alignment,
                     const std::nothrow_t&) noexcept {
  return Allocate(size, static_cast<size_t>(alignment));
}

void operator delete(void* pointer) noexcept {
  Deallocate(pointer);
}

void operator delete[](void* pointer) noexcept {
  Deallocate(pointer);
}

void operator delete(void* pointer, size_t) noexcept {
  Deallocate(pointer);
}

void operator delete[](void* pointer, size_t) noexcept {
  Deallocate(pointer);
}

void operator delete(void* pointer, const std::nothrow_t&) noexcept {
  Deallocate(pointer);
}

void operator delete[](void* pointer, const std::nothrow_t&) noexcept {
  Deallocate(pointer);
}

void operator delete(void* pointer, std::align_val_t) noexcept {
  Deallocate(pointer);
}

void operator delete[](void* pointer, std::align_val_t) noexcept {
  Deallocate(pointer);
}

void operator delete(void* pointer, size_t, std::align_val_t) noexcept {
  Deallocate(pointer);
}

void operator delete[](void* pointer, size_t, std::align_val_t) noexcept {
  Deallocate(pointer);
}

void operator delete(void* pointer, std::align_val_t,
                     const std::nothrow_t&) noexcept {
  Deallocate(pointer);
}

void operator delete[](void* pointer, std::align_val_t,
                       const std::nothrow_t&) noexcept {
  Deallocate(pointer);
}

// 进程退出时自动 dump。注册在第一次分配时（几乎是最早期），因此 atexit
// 的执行顺序在绝大多数静态析构之后。
namespace {
std::atomic<bool> g_installer_registered{false};

struct AtexitInstaller {
  AtexitInstaller() {
    if (!g_installer_registered.exchange(true)) {
      std::atexit(DumpAtExit);
    }
  }
};
AtexitInstaller g_atexit_installer;
}  // namespace
