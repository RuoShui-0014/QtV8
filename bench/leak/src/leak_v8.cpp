// V8 embedder leak test.
//
// Runs the same script repeatedly in one isolate and records:
//   1) V8 heap (used_heap_size / total_heap_size);
//   2) cppgc heap (CollectStatistics used/committed/resident);
//   3) process private bytes / working set.
//
// The environment mirrors the product RunManager::Init()/IsolateHandle:
// CppHeap + ThreadState + V8PerIsolateData + uv RunLoop + Dao global template,
// so scripts can use the generated Request/Event/setTimeout bindings.
//
// NOTE: v8_monolith defines its own operator new/delete (allocator shim), so
// this target must NOT link alloc_tracker.cpp. C++ heap evidence comes from
// leak_runloop / leak_net instead.
#include <windows.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <cppgc/platform.h>
#include <libplatform/libplatform.h>
#include <v8-cppgc.h>
#include <v8.h>

#include "bench_mem.h"
#include "base/ref_counter.h"
#include "core_sdk/dao.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"
#include "v8_embedded/script_state.h"
#include "v8_embedded/scope_handle.h"
#include "v8_embedded/thread_state.h"
#include "v8_embedded/v8_binding.h"
#include "v8_embedded/v8_foreground_task_runner.h"
#include "v8_embedded/v8_initialize.h"
#include "v8_embedded/v8_per_isolate_data.h"
#include "v8_embedded/wrapper_type_info.h"

namespace {

struct Options {
  std::string mode{"objects"};
  int rounds{5};
  int count{20000};
  std::string url{"http://127.0.0.1:18080/"};
  int pump_ms{800};
};

Options ParseOptions(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const char* arg = argv[i];
    auto value = [&](const char* name) -> const char* {
      const size_t length = std::strlen(name);
      if (std::strncmp(arg, name, length) == 0 && arg[length] == '=') {
        return arg + length + 1;
      }
      return nullptr;
    };
    if (const char* v = value("--mode")) {
      options.mode = v;
    } else if (const char* v = value("--rounds")) {
      options.rounds = std::max(1, std::atoi(v));
    } else if (const char* v = value("--count")) {
      options.count = std::max(1, std::atoi(v));
    } else if (const char* v = value("--url")) {
      options.url = v;
    } else if (const char* v = value("--pump-ms")) {
      options.pump_ms = std::max(1, std::atoi(v));
    }
  }
  return options;
}

struct HeapStats {
  size_t v8_used{0};
  size_t v8_total{0};
  size_t cppgc_used{0};
  size_t cppgc_committed{0};
  size_t cppgc_resident{0};
};

// Process-wide V8 platform (initialized/destroyed once).
class V8Runtime {
 public:
  bool Init() {
    v8::V8::SetFlagsFromString("--expose-gc");
    platform_ = v8::platform::NewDefaultPlatform(
        2, v8::platform::IdleTaskSupport::kEnabled);
    if (!platform_) {
      return false;
    }
    v8::V8::InitializePlatform(platform_.get());
    v8::V8::Initialize();
    return true;
  }

  ~V8Runtime() {
    cppgc::ShutdownProcess();
    v8::V8::Dispose();
    v8::V8::DisposePlatform();
    platform_.reset();
  }

  v8::Platform* platform() const { return platform_.get(); }

 private:
  std::unique_ptr<v8::Platform> platform_;
};

// One isolate + context, lifecycle aligned with product IsolateHandle.
class IsolateEnv {
 public:
  explicit IsolateEnv(v8::Platform* platform) : platform_{platform} {}

  ~IsolateEnv() { Dispose(); }

  bool Init() {
    cpp_heap_ = v8::CppHeap::Create(platform_, v8::CppHeapCreateParams{{}});
    embd::ThreadState::AttachThread(cpp_heap_->GetAllocationHandle(),
                                    cpp_heap_->GetHeapHandle());

    array_buffer_ = std::shared_ptr<v8::ArrayBuffer::Allocator>(
        v8::ArrayBuffer::Allocator::NewDefaultAllocator());
    create_params_ = std::make_unique<v8::Isolate::CreateParams>();
    create_params_->array_buffer_allocator = array_buffer_.get();
    // Ownership is transferred to V8 (freed by Isolate::Dispose), same as
    // IsolateHandle.
    create_params_->cpp_heap = cpp_heap_.release();

    isolate_ = v8::Isolate::Allocate();
    run_loop_ = dao::base::RefCounter<uv::RunLoop>(new uv::RunLoop{});
    auto uv_task_runner = run_loop_->GetDefaultTaskRunner();
    auto best_effort = std::make_shared<embd::V8ForegroundTaskRunner>(
        isolate_, uv_task_runner, v8::TaskPriority::kBestEffort);
    auto user_visible = std::make_shared<embd::V8ForegroundTaskRunner>(
        isolate_, uv_task_runner, v8::TaskPriority::kUserVisible);
    auto user_blocking = std::make_shared<embd::V8ForegroundTaskRunner>(
        isolate_, uv_task_runner, v8::TaskPriority::kUserBlocking);
    per_isolate_data_ = std::make_unique<embd::V8PerIsolateData>(
        isolate_, best_effort, user_visible, user_blocking, uv_task_runner);
    v8::Isolate::Initialize(isolate_, *create_params_);
    embd::V8Initialize::InitializeIsolate(isolate_);
    isolate_scope_ = std::make_unique<v8::Isolate::Scope>(isolate_);

    v8::HandleScope handle_scope{isolate_};
    const v8::Local<v8::ObjectTemplate> global_template{
        qtv8::Dao::GetStaticWrapperTypeInfoV2()->GetV8InstanceTemplate(
            isolate_)};
    context_ = embd::ScopeHandle<v8::Context>(
        isolate_, v8::Context::New(isolate_, nullptr, global_template, {}));
    v8::Context::Scope context_scope{context_.Get()};
    script_state_ = embd::ScriptState::Create(isolate_, context_.Get());
    qtv8::Dao* window{embd::MakeThreadCppgcObject<qtv8::Dao>()};
    window->AssociateWithWrapper(isolate_, context_.Get()->Global());
    return true;
  }

  bool RunScript(const std::string& code, const char* name) {
    v8::HandleScope handle_scope{isolate_};
    v8::Context::Scope context_scope{context_.Get()};
    v8::TryCatch try_catch{isolate_};
    const v8::Local<v8::String> source{embd::V8String(isolate_, code.c_str())};
    v8::ScriptOrigin origin{embd::V8String(isolate_, name)};
    v8::Local<v8::Script> script;
    if (!v8::Script::Compile(context_.Get(), source, &origin)
             .ToLocal(&script)) {
      PrintException(try_catch);
      return false;
    }
    v8::Local<v8::Value> result;
    if (!script->Run(context_.Get()).ToLocal(&result)) {
      PrintException(try_catch);
      return false;
    }
    return true;
  }

  void PumpLoop(int milliseconds) {
    run_loop_->GetDefaultTaskRunner()->PostTimeoutTask(
        [this] { run_loop_->Stop(); },
        static_cast<uint64_t>(milliseconds));
    run_loop_->Run();
  }

  void ForceGC() {
    isolate_->LowMemoryNotification();
    isolate_->LowMemoryNotification();
  }

  HeapStats CollectStats() {
    HeapStats stats;
    v8::HeapStatistics heap_statistics;
    isolate_->GetHeapStatistics(&heap_statistics);
    stats.v8_used = heap_statistics.used_heap_size();
    stats.v8_total = heap_statistics.total_heap_size();
    if (v8::CppHeap* cpp_heap = isolate_->GetCppHeap(); cpp_heap != nullptr) {
      const cppgc::HeapStatistics cppgc_statistics{
          cpp_heap->CollectStatistics(cppgc::HeapStatistics::kBrief)};
      stats.cppgc_used = cppgc_statistics.used_size_bytes;
      stats.cppgc_committed = cppgc_statistics.committed_size_bytes;
      stats.cppgc_resident = cppgc_statistics.resident_size_bytes;
    }
    return stats;
  }

  void Dispose() {
    if (isolate_ == nullptr) {
      return;
    }
    context_.Clear();
    script_state_ = nullptr;
    isolate_scope_.reset();
    per_isolate_data_.reset();
    isolate_->Dispose();
    isolate_ = nullptr;
    embd::ThreadState::DetachThread(embd::ThreadState::GetState());
    run_loop_.Reset();
    array_buffer_.reset();
    create_params_.reset();
  }

 private:
  void PrintException(v8::TryCatch& try_catch) {
    if (!try_catch.HasCaught()) {
      std::printf("  script failed without exception\n");
      return;
    }
    v8::String::Utf8Value message{isolate_, try_catch.Exception()};
    std::printf("  script exception: %s\n",
                message.length() > 0 ? *message : "<non-string>");
  }

  v8::Platform* platform_{nullptr};
  std::unique_ptr<v8::CppHeap> cpp_heap_;
  std::shared_ptr<v8::ArrayBuffer::Allocator> array_buffer_;
  std::unique_ptr<v8::Isolate::CreateParams> create_params_;
  v8::Isolate* isolate_{nullptr};
  dao::base::RefCounter<uv::RunLoop> run_loop_;
  std::unique_ptr<embd::V8PerIsolateData> per_isolate_data_;
  std::unique_ptr<v8::Isolate::Scope> isolate_scope_;
  embd::ScopeHandle<v8::Context> context_;
  embd::ScriptState* script_state_{nullptr};
};

struct StatsDelta {
  int64_t v8_used{0};
  int64_t v8_total{0};
  int64_t cppgc_used{0};
  int64_t cppgc_committed{0};
};

StatsDelta Delta(const HeapStats& before, const HeapStats& after) {
  StatsDelta delta;
  delta.v8_used = static_cast<int64_t>(after.v8_used) -
                  static_cast<int64_t>(before.v8_used);
  delta.v8_total = static_cast<int64_t>(after.v8_total) -
                   static_cast<int64_t>(before.v8_total);
  delta.cppgc_used = static_cast<int64_t>(after.cppgc_used) -
                     static_cast<int64_t>(before.cppgc_used);
  delta.cppgc_committed = static_cast<int64_t>(after.cppgc_committed) -
                          static_cast<int64_t>(before.cppgc_committed);
  return delta;
}

// Every script is wrapped in an IIFE so top-level lexical declarations do not
// collide when the same script is compiled again in the same context.
std::string BuildObjectsScript(int count) {
  return "(() => {\n"
         "  const a = [];\n"
         "  for (let i = 0; i < " +
         std::to_string(count) +
         "; ++i) { a.push(new Request()); }\n"
         "  a.length = 0;\n"
         "  if (typeof gc === 'function') { gc(); }\n"
         "})();\n";
}

std::string BuildTimersScript(int count) {
  return "(() => {\n"
         "  for (let i = 0; i < " +
         std::to_string(count) +
         "; ++i) { setTimeout(() => {}, 0); }\n"
         "})();\n";
}

// setTimeout followed immediately by clearTimeout: the queued task and its
// cppgc::Persistent<TimerCallback> handler stay in the delayed heap until the
// original deadline, so a 1h delay makes the retention easy to see.
std::string BuildClearTimersScript(int count) {
  return "(() => {\n"
         "  for (let i = 0; i < " +
         std::to_string(count) +
         "; ++i) { const id = setTimeout(() => {}, 3600000); "
         "clearTimeout(id); }\n"
         "})();\n";
}

std::string BuildCompileScript(int count) {
  std::string code{"(() => {\nlet acc = 0;\n"};
  for (int i = 0; i < count; ++i) {
    code += "function f" + std::to_string(i) + "() { return " +
            std::to_string(i) + "; } acc += f" + std::to_string(i) + "();\n";
  }
  code += "if (typeof gc === 'function') { gc(); }\n})();\n";
  return code;
}

std::string BuildSyncXhrScript(int count, const std::string& url) {
  return "(() => {\n"
         "  for (let i = 0; i < " +
         std::to_string(count) +
         "; ++i) {\n"
         "    const r = new Request();\n"
         "    r.open('GET', '" +
         url +
         "', false);\n"
         "    r.send();\n"
         "    if (r.status !== 200) { throw new Error('status ' + r.status); "
         "}\n"
         "  }\n"
         "  if (typeof gc === 'function') { gc(); }\n"
         "})();\n";
}

std::string BuildSmokeScript() {
  return "(() => {\n"
         "const r = new Request();\n"
         "if (typeof r.open !== 'function') { throw new Error('no Request'); "
         "}\n"
         "if (typeof setTimeout !== 'function') { throw new Error('no timer'); "
         "}\n"
         "})();\n";
}

void PrintRound(const Options& options, int round, const HeapStats& before,
                const HeapStats& after) {
  const StatsDelta delta = Delta(before, after);
  std::printf(
      "\n[round %d/%d] mode=%s count=%d\n"
      "  heap: v8_used=%zu KiB (delta %+lld) v8_total=%zu KiB "
      "(delta %+lld)\n"
      "  cppgc: used=%zu KiB (delta %+lld) committed=%zu KiB "
      "(delta %+lld) resident=%zu KiB\n",
      round + 1, options.rounds, options.mode.c_str(), options.count,
      after.v8_used / 1024, static_cast<long long>(delta.v8_used / 1024),
      after.v8_total / 1024, static_cast<long long>(delta.v8_total / 1024),
      after.cppgc_used / 1024, static_cast<long long>(delta.cppgc_used / 1024),
      after.cppgc_committed / 1024,
      static_cast<long long>(delta.cppgc_committed / 1024),
      after.cppgc_resident / 1024);
  leak::PrintMemUsage("mem");
}

int RunIsolateCycles(const Options& options, V8Runtime& runtime) {
  std::printf("isolate-cycles: rounds=%d count=%d\n", options.rounds,
              options.count);
  leak::PrintMemUsage("baseline");
  for (int round = 0; round < options.rounds; ++round) {
    {
      IsolateEnv env(runtime.platform());
      if (!env.Init()) {
        std::fprintf(stderr, "isolate init failed\n");
        return 1;
      }
      if (!env.RunScript(BuildObjectsScript(options.count), "objects.js")) {
        return 1;
      }
      env.ForceGC();
      const HeapStats stats = env.CollectStats();
      std::printf("\n[cycle %d/%d] v8_used=%zu KiB cppgc_used=%zu KiB\n",
                  round + 1, options.rounds, stats.v8_used / 1024,
                  stats.cppgc_used / 1024);
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
    leak::PrintMemUsage("mem");
  }
  return 0;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = ParseOptions(argc, argv);

  V8Runtime runtime;
  if (!runtime.Init()) {
    std::fprintf(stderr, "v8 platform init failed\n");
    return 1;
  }

  if (options.mode == "isolate-cycles") {
    return RunIsolateCycles(options, runtime);
  }

  IsolateEnv env(runtime.platform());
  if (!env.Init()) {
    std::fprintf(stderr, "isolate init failed\n");
    return 1;
  }
  std::printf("leak_v8: mode=%s rounds=%d count=%d url=%s\n",
              options.mode.c_str(), options.rounds, options.count,
              options.url.c_str());
  if (!env.RunScript(BuildSmokeScript(), "smoke.js")) {
    return 1;
  }

  const HeapStats baseline_stats = env.CollectStats();
  std::printf(
      "baseline: v8_used=%zu KiB cppgc_used=%zu KiB cppgc_committed=%zu KiB\n",
      baseline_stats.v8_used / 1024, baseline_stats.cppgc_used / 1024,
      baseline_stats.cppgc_committed / 1024);
  leak::PrintMemUsage("baseline");

  for (int round = 0; round < options.rounds; ++round) {
    const HeapStats before = env.CollectStats();
    bool ok = true;
    if (options.mode == "objects") {
      ok = env.RunScript(BuildObjectsScript(options.count), "objects.js");
    } else if (options.mode == "timers") {
      ok = env.RunScript(BuildTimersScript(options.count), "timers.js");
      if (ok) {
        env.PumpLoop(options.pump_ms);
      }
    } else if (options.mode == "clear-timers") {
      ok = env.RunScript(BuildClearTimersScript(options.count),
                         "clear_timers.js");
    } else if (options.mode == "compile") {
      ok = env.RunScript(BuildCompileScript(options.count), "compile.js");
    } else if (options.mode == "sync-xhr") {
      ok = env.RunScript(BuildSyncXhrScript(options.count, options.url),
                         "sync_xhr.js");
    } else {
      std::fprintf(stderr, "unknown mode: %s\n", options.mode.c_str());
      return 1;
    }
    if (!ok) {
      return 1;
    }
    env.PumpLoop(20);
    env.ForceGC();
    const HeapStats after = env.CollectStats();
    PrintRound(options, round, before, after);
  }

  env.Dispose();
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  leak::PrintMemUsage("after-dispose");
  return 0;
}
