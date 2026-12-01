// run_loop 定时器注册表泄漏测试。
//
// SequenceManager::PostDelayedTask() 会往 timer_registry_ 插入一条 TimerInfo；
// 只有 CancelTimer() 会 erase。一次性延时任务正常触发后条目仍然留在表里，
// 因此 setTimeout / V8 PostDelayedTask 每调用一次就永久增加一条记录。
//
// 本程序用同样的 SequenceManager 投递 N 个一次性延时任务，重复多个阶段，
// 观察 alloc_tracker 的 live blocks/bytes 是否线性增长；最后销毁 RunLoop，
// 观察这些记录是否随之释放（证明是"loop 生命周期内不回收"，而不是不可达泄漏）。
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#include "alloc_tracker.h"
#include "bench_mem.h"
#include "dao-base/ref_counter.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"

namespace {

struct Options {
  int phases{5};
  int tasks{20000};
  int delay_ms{1};
  std::string mode{"timeout"};  // timeout | interval
  bool stacks{false};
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
    if (const char* v = value("--phases")) {
      options.phases = std::max(1, std::atoi(v));
    } else if (const char* v = value("--tasks")) {
      options.tasks = std::max(1, std::atoi(v));
    } else if (const char* v = value("--delay")) {
      options.delay_ms = std::max(0, std::atoi(v));
    } else if (const char* v = value("--mode")) {
      options.mode = v;
    } else if (std::strcmp(arg, "--stacks") == 0) {
      options.stacks = true;
    }
  }
  return options;
}

}  // namespace

int main(int argc, char** argv) {
  const Options options = ParseOptions(argc, argv);
  if (options.stacks) {
    leak::SetCaptureStacks(true);
  }
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  std::printf("leak_runloop: mode=%s phases=%d tasks/phase=%d delay=%dms\n",
              options.mode.c_str(), options.phases, options.tasks,
              options.delay_ms);

  const uint64_t startup_baseline = leak::GetSnapshot().seq;
  auto loop = dao::dao::dao::dao::base::RefCounter<uv::RunLoop>(new uv::RunLoop{});
  auto runner = loop->GetDefaultTaskRunner();

  const uint64_t baseline = leak::GetSnapshot().seq;
  leak::SetExitBaseline(baseline);
  leak::PrintMemUsage("baseline");
  leak::PrintSummary("alloc-baseline", baseline);

  for (int phase = 0; phase < options.phases; ++phase) {
    std::atomic<int> fired{0};
    const bool interval = options.mode == "interval";
    for (int i = 0; i < options.tasks; ++i) {
      if (interval) {
        runner->PostIntervalTask(
            [&fired] { fired.fetch_add(1, std::memory_order_relaxed); },
            static_cast<uint64_t>(options.delay_ms));
      } else {
        runner->PostTimeoutTask(
            [&fired] { fired.fetch_add(1, std::memory_order_relaxed); },
            static_cast<uint64_t>(options.delay_ms));
      }
    }

    std::thread loop_thread([&loop] { loop->Run(); });
    while (fired.load(std::memory_order_acquire) < options.tasks) {
      std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    loop->Stop();
    loop_thread.join();
    std::this_thread::sleep_for(std::chrono::milliseconds(100));

    std::printf("\n[phase %d/%d] fired=%d\n", phase + 1, options.phases,
                fired.load());
    leak::PrintMemUsage("mem");
    leak::PrintSummary("alloc", baseline);
    if (options.stacks && phase == 0) {
      leak::PrintLeaksSince(baseline, 5);
    }
  }

  std::printf("\n=== destroying RunLoop ===\n");
  loop.Reset();
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  leak::PrintMemUsage("after-loop-reset");
  leak::PrintSummary("alloc-after-loop-reset", baseline);
  // RunLoop 销毁后 SequenceManager 仍被 TaskRunner 引用；释放最后一个
  // TaskRunner 才会真正销毁 registry。产品里对应 IsolateHandle 析构时
  // per_isolate_data_.reset() 释放 uv::TaskRunner。
  runner.Reset();
  std::this_thread::sleep_for(std::chrono::milliseconds(100));
  leak::PrintMemUsage("after-task-runner-reset");
  leak::PrintSummary("alloc-after-task-runner-reset", baseline);
  // 检查 RunLoop 的 uv_loop_t / uv_async_t 是否随析构释放：从创建 RunLoop
  // 之前的快照算起，这里应该回到 0。
  leak::PrintSummary("alloc-after-loop-destroyed", startup_baseline);
  leak::PrintLeaksSince(startup_baseline, 5);
  return 0;
}
