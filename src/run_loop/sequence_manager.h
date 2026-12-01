#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

#include "dao-base/callback.h"
#include "dao-base/config.h"
#include "dao-base/hash_map.h"
#include "dao-base/ref_counter.h"
#include "run_loop/pending_task.h"
#include "run_loop/task_queue.h"
#include "run_loop/task_queue_selector.h"
#include "run_loop/task_traits.h"
#include "uv.h"

namespace uv {

// 与 Chromium base/task/sequence_manager/sequence_manager_impl.h 对应。
// 管理每个优先级一个的 TaskQueue，并通过 TaskQueueSelector 选择下一个要
// 运行的任务；由 libuv 的 uv_async 与单一唤醒定时器驱动。
class BASE_EXPORT SequenceManager final
    : public dao::base::ThreadSafeRefCounter<SequenceManager> {
 public:
  explicit SequenceManager(uv_loop_t* uv_loop);
  ~SequenceManager();

  uv_loop_t* uv_loop() const { return uv_loop_; }
  uv_async_t* uv_async() const { return uv_async_; }
  void SetAsyncHandle(uv_async_t* uv_async);

  // 投递接口（供 TaskRunner 使用；任何线程可调用）。
  void PostTask(TaskPriority priority, dao::base::Callback<void()> callback);
  int64_t PostDelayedTask(TaskPriority priority,
                          uint64_t delay_ms,
                          dao::base::Callback<void()> callback,
                          bool is_interval);
  void CancelTimer(int64_t timer_id);

  // 由 uv_async / uv_timer 回调驱动：执行一批任务（work batch）。
  void RunTasks();

  // 进入/退出嵌套事件循环（如 V8 调试器暂停）。
  // 调试暂停时 isolate 在 RunTasks() 内嵌套 uv_run，外层 in_run_tasks_ 仍为
  // true，会挡住嵌套期间新投递的任务（如调试器消息）。进入嵌套前需要重置
  // 该标志，使嵌套循环能正常处理新任务；退出时恢复，避免外层 work batch
  // 期间重入。
  // 此外，嵌套（暂停）期间置 nested_pause_，使 RunTasks() 跳过普通任务
  // （XHR onload / setTimeout 等宏任务），让它们排在当前脚本宏任务结束后
  // 再执行（与 Chromium 调试暂停语义一致）。调试器消息由 InspectorAgent
  // 的嵌套循环直接处理，不依赖 RunTasks。
  void EnterNestedRun() {
    in_run_tasks_ = false;
    nested_pause_ = true;
  }
  void ExitNestedRun() {
    in_run_tasks_ = true;
    nested_pause_ = false;
    // 暂停期间有任务（如 onload）被跳过，恢复后重新唤醒处理。
    NotifyAsync();
  }

  // 事件循环退出前调用：停止定时器并丢弃未完成任务。
  void Shutdown();

  int64_t GetNextSequenceNumber() {
    return enqueue_order_.fetch_add(1, std::memory_order_relaxed);
  }

 private:
  void ReloadEmptyWorkQueues();
  void MoveReadyDelayedTasksToWorkQueues(uint64_t now_ms);
  void RequeueIntervalTask(const PendingTask& task, uint64_t now_ms);
  void ScheduleWakeUp();
  void ArmTimer(uint64_t delay_ms);
  void StopTimer();
  void EnsureTimer();
  void NotifyAsync();

  static size_t ToQueueIndex(TaskPriority priority) {
    return static_cast<size_t>(priority);
  }

  uv_loop_t* uv_loop_{};
  uv_async_t* uv_async_{};
  uv_timer_t wakeup_timer_{};
  bool timer_initialized_{false};

  std::array<std::unique_ptr<TaskQueue>, kTaskPriorityCount> queues_;
  TaskQueueSelector selector_;
  std::atomic_int64_t enqueue_order_{0};
  std::atomic_int64_t timer_index_{0};

  struct TimerInfo {
    TaskPriority priority{TaskPriority::kUserVisible};
    uint64_t period_ms{0};  // interval 周期；timeout 为 0
    std::shared_ptr<std::atomic_bool> cancel_token;
  };
  std::mutex timer_registry_mutex_;
  dao::base::FlatHashMap<int64_t, TimerInfo> timer_registry_;

  bool in_run_tasks_{false};
  bool nested_pause_{false};
  bool shutdown_{false};
};

}  // namespace uv
