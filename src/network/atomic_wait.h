#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>

#if defined(_MSC_VER)
#include <intrin.h>
#endif

// 轻量级的“原子标志 + 等待/唤醒”原语：用 OS 的地址等待（Windows
// WaitOnAddress / Linux futex）替代 mutex + condition_variable，用于
// NetworkService::Execute 的同步等待（每请求少两次锁操作与一次 notify）。
//
// 语义与 std::atomic::wait 类似，但支持超时（std::atomic::wait 没有超时）。

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#ifdef _MSC_VER
#pragma comment(lib, "synchronization.lib")
#endif
#else
#include <linux/futex.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <cerrno>
#include <ctime>
#endif

namespace net {

namespace atomic_wait_detail {

inline void CpuRelax() {
#if defined(_MSC_VER)
  _mm_pause();
#elif defined(__x86_64__) || defined(__i386__)
  __builtin_ia32_pause();
#else
  std::this_thread::yield();
#endif
}

}  // namespace atomic_wait_detail

// 等待 flag 从 expected 变成其它值；返回 false 表示超时。
inline bool WaitForAtomicFlag(std::atomic<uint32_t>* flag,
                              uint32_t expected,
                              int timeout_ms) {
#if defined(_WIN32)
  // 先在调用线程自旋一小段时间：同步 Execute 的响应通常在几微秒内到达，
  // 避免一次「阻塞→唤醒」的上下文切换。
  const auto spin_deadline =
      std::chrono::steady_clock::now() + std::chrono::microseconds(5);
  while (std::chrono::steady_clock::now() < spin_deadline) {
    if (flag->load(std::memory_order_acquire) != expected) {
      return true;
    }
    atomic_wait_detail::CpuRelax();
  }
  if (flag->load(std::memory_order_acquire) != expected) {
    return true;
  }
  const ULONGLONG start = GetTickCount64();
  const ULONGLONG deadline =
      timeout_ms > 0 ? start + static_cast<ULONGLONG>(timeout_ms) : 0;
  for (;;) {
    if (flag->load(std::memory_order_acquire) != expected) {
      return true;
    }
    DWORD remaining = INFINITE;
    if (deadline != 0) {
      const ULONGLONG now = GetTickCount64();
      if (now >= deadline) {
        return flag->load(std::memory_order_acquire) != expected;
      }
      remaining = static_cast<DWORD>(deadline - now);
    }
    // WaitOnAddress 允许伪唤醒：返回后必须重新检查标志。
    WaitOnAddress(flag, &expected, sizeof(uint32_t), remaining);
  }
#else
  timespec deadline{};
  clock_gettime(CLOCK_MONOTONIC, &deadline);
  deadline.tv_sec += timeout_ms / 1000;
  deadline.tv_nsec += static_cast<long>(timeout_ms % 1000) * 1000000L;
  if (deadline.tv_nsec >= 1000000000L) {
    deadline.tv_sec += 1;
    deadline.tv_nsec -= 1000000000L;
  }
  for (;;) {
    const uint32_t value = flag->load(std::memory_order_acquire);
    if (value != expected) {
      return true;
    }
    const long result =
        syscall(SYS_futex, reinterpret_cast<uint32_t*>(flag),
                FUTEX_WAIT_PRIVATE, expected, &deadline, nullptr, 0);
    if (result == 0 || errno == EAGAIN || errno == EINTR) {
      continue;
    }
    if (errno == ETIMEDOUT) {
      return flag->load(std::memory_order_acquire) != expected;
    }
    return false;
  }
#endif
}

inline void WakeAtomicFlag(std::atomic<uint32_t>* flag) {
#if defined(_WIN32)
  WakeByAddressSingle(flag);
#else
  syscall(SYS_futex, reinterpret_cast<uint32_t*>(flag), FUTEX_WAKE_PRIVATE, 1,
          nullptr, nullptr, 0);
#endif
}

}  // namespace net
