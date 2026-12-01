#include "run_loop/sequence_manager.h"

#include <utility>

namespace uv {

namespace {

void OnWakeUpTimer(uv_timer_t* handle) {
  auto* manager = reinterpret_cast<SequenceManager*>(handle->data);
  manager->RunTasks();
}

}  // namespace

SequenceManager::SequenceManager(uv_loop_t* uv_loop) : uv_loop_{uv_loop} {
  for (size_t i = 0; i < kTaskPriorityCount; ++i) {
    queues_[i] =
        std::make_unique<TaskQueue>(this, static_cast<TaskPriority>(i));
    selector_.AddTaskQueue(queues_[i].get());
  }
}

SequenceManager::~SequenceManager() = default;

void SequenceManager::SetAsyncHandle(uv_async_t* uv_async) {
  uv_async_ = uv_async;
}

void SequenceManager::PostTask(TaskPriority priority,
                               dao::base::Callback<void()> callback) {
  PendingTask task;
  task.callback = std::move(callback);
  task.priority = priority;
  task.enqueue_order = GetNextSequenceNumber();
  queues_[ToQueueIndex(priority)]->PushImmediateTask(std::move(task));
  NotifyAsync();
}

int64_t SequenceManager::PostDelayedTask(TaskPriority priority,
                                         uint64_t delay_ms,
                                         dao::base::Callback<void()> callback,
                                         bool is_interval) {
  const int64_t timer_id = timer_index_.fetch_add(1, std::memory_order_relaxed);
  const uint64_t now_ms = uv_hrtime() / 1000000;

  PendingTask task;
  task.priority = priority;
  task.post_order = GetNextSequenceNumber();
  task.delayed_run_time = now_ms + delay_ms;
  task.timer_id = timer_id;
  task.is_interval = is_interval;
  auto cancel_token = std::make_shared<std::atomic_bool>(false);
  task.cancel_token = cancel_token;
  if (is_interval) {
    // interval 任务需要重复投递，因此用 shared_ptr 包装同一回调。
    task.interval_callback =
        std::make_shared<dao::base::Callback<void()>>(std::move(callback));
  } else {
    task.callback = std::move(callback);
  }

  queues_[ToQueueIndex(priority)]->PushDelayedTask(std::move(task));

  {
    std::lock_guard lock{timer_registry_mutex_};
    timer_registry_[timer_id] = {priority, is_interval ? delay_ms : 0,
                                 std::move(cancel_token)};
  }
  NotifyAsync();
  return timer_id;
}

void SequenceManager::CancelTimer(int64_t timer_id) {
  {
    std::lock_guard lock{timer_registry_mutex_};
    const auto it = timer_registry_.find(timer_id);
    if (it != timer_registry_.end()) {
      it->second.cancel_token->store(true, std::memory_order_relaxed);
      timer_registry_.erase(it);
    }
  }
  // 只置取消标记不够：任务会一直留在延迟堆里（连同它捕获的 persistent /
  // JS 闭包）直到原截止时间。这里立刻把任务从延迟堆移除，让回调立即释放。
  // 注意不要持 timer_registry_mutex_ 调这里，避免和 PostDelayedTask 的
  // 「先延迟堆锁、后注册表锁」顺序形成死锁。
  for (auto& queue : queues_) {
    queue->RemoveDelayedTask(timer_id);
  }
}

void SequenceManager::RunTasks() {
  if (shutdown_ || in_run_tasks_ || !uv_async_) {
    return;
  }
  if (nested_pause_) {
    // 调试暂停（嵌套事件循环）期间：不执行普通任务。XHR onload /
    // setTimeout 等宏任务应排在当前脚本宏任务结束后执行，而不是在脚本
    // 暂停期间触发（与 Chromium 调试暂停语义一致）。任务留在队列中，
    // 恢复时由 ExitNestedRun() 的 NotifyAsync() 重新唤醒处理。调试器
    // 消息由 InspectorAgent 的嵌套循环直接 PumpPendingOps()，不走这里。
    return;
  }
  in_run_tasks_ = true;

  ReloadEmptyWorkQueues();
  const uint64_t now_ms = uv_hrtime() / 1000000;
  MoveReadyDelayedTasksToWorkQueues(now_ms);

  // 与 Chromium 的 work batch 一致：一次 RunTasks 最多执行一批任务，
  // 之后让出事件循环，避免长时间阻塞 I/O 与其他事件。
  constexpr int kWorkBatchSize = 10;
  int executed = 0;
  while (executed < kWorkBatchSize) {
    WorkQueue* work_queue = selector_.SelectWorkQueueToService();
    if (!work_queue) {
      break;
    }
    PendingTask task = work_queue->TakeTaskFromWorkQueue();
    if (task.cancel_token &&
        task.cancel_token->load(std::memory_order_relaxed)) {
      // CancelTimer 已经删过注册表；这里再擦一次，覆盖“标记已置位但注册表
      // 条目仍在”的异常路径，避免条目永久残留。
      if (task.timer_id >= 0) {
        std::lock_guard lock{timer_registry_mutex_};
        timer_registry_.erase(task.timer_id);
      }
      continue;  // 已取消，丢弃。
    }
    if (task.is_interval && task.interval_callback) {
      // 先按注册表里的周期重新入队，再执行本次回调（回调里可能 clearInterval）。
      RequeueIntervalTask(task, now_ms);
      (*task.interval_callback)();
    } else {
      // 一次性延时任务执行后不会再被 arm/requeue，对应的 TimerInfo 到此
      // 生命周期结束。旧实现只在这里漏掉 erase，导致每个 setTimeout 永久
      // 泄漏一个注册表条目（见 bench/leak）。
      if (task.timer_id >= 0) {
        std::lock_guard lock{timer_registry_mutex_};
        timer_registry_.erase(task.timer_id);
      }
      std::move(task.callback)();
    }
    ++executed;
  }

  // 批次执行期间可能有新任务投递到 incoming 队列，reload 一次后再决定
  // 是继续处理（异步唤醒）还是进入延迟唤醒。
  ReloadEmptyWorkQueues();
  if (selector_.GetHighestPendingPriority()) {
    NotifyAsync();
  } else {
    ScheduleWakeUp();
  }

  in_run_tasks_ = false;
}

void SequenceManager::Shutdown() {
  shutdown_ = true;
  StopTimer();
  {
    std::lock_guard lock{timer_registry_mutex_};
    timer_registry_.clear();
  }
  // RunLoop 析构会 delete uv_async；若 TaskRunner 比 RunLoop 活得久，
  // 这里断开指针，避免后续 NotifyAsync 访问已释放的 handle。
  uv_async_ = nullptr;
  for (auto& queue : queues_) {
    queue->ClearAll();
  }
}

void SequenceManager::ReloadEmptyWorkQueues() {
  for (auto& queue : queues_) {
    queue->ReloadEmptyImmediateWorkQueue();
  }
}

void SequenceManager::MoveReadyDelayedTasksToWorkQueues(uint64_t now_ms) {
  const int64_t delayed_group_enqueue_order = GetNextSequenceNumber();
  for (auto& queue : queues_) {
    queue->MoveReadyDelayedTasksToWorkQueue(now_ms,
                                            delayed_group_enqueue_order);
  }
}

void SequenceManager::RequeueIntervalTask(const PendingTask& task,
                                          uint64_t now_ms) {
  TimerInfo info;
  {
    std::lock_guard lock{timer_registry_mutex_};
    const auto it = timer_registry_.find(task.timer_id);
    if (it == timer_registry_.end()) {
      return;
    }
    info = it->second;
  }
  if (!info.cancel_token ||
      info.cancel_token->load(std::memory_order_relaxed) ||
      info.period_ms == 0) {
    return;
  }
  PendingTask next;
  next.interval_callback = task.interval_callback;
  next.priority = info.priority;
  next.post_order = GetNextSequenceNumber();
  next.delayed_run_time = now_ms + info.period_ms;
  next.timer_id = task.timer_id;
  next.is_interval = true;
  next.cancel_token = info.cancel_token;
  queues_[ToQueueIndex(info.priority)]->PushDelayedTask(std::move(next));
}

void SequenceManager::ScheduleWakeUp() {
  uint64_t next = 0;
  for (const auto& queue : queues_) {
    const uint64_t t = queue->GetNextDelayedRunTime();
    if (t != 0 && (next == 0 || t < next)) {
      next = t;
    }
  }
  if (next == 0) {
    StopTimer();
    return;
  }
  const uint64_t now_ms = uv_hrtime() / 1000000;
  if (next <= now_ms) {
    NotifyAsync();
    return;
  }
  ArmTimer(next - now_ms);
}

void SequenceManager::ArmTimer(uint64_t delay_ms) {
  EnsureTimer();
  uv_timer_start(&wakeup_timer_, OnWakeUpTimer, delay_ms, 0);
}

void SequenceManager::StopTimer() {
  if (timer_initialized_) {
    uv_timer_stop(&wakeup_timer_);
  }
}

void SequenceManager::EnsureTimer() {
  if (timer_initialized_) {
    return;
  }
  uv_timer_init(uv_loop_, &wakeup_timer_);
  wakeup_timer_.data = this;
  uv_unref(reinterpret_cast<uv_handle_t*>(&wakeup_timer_));
  timer_initialized_ = true;
}

void SequenceManager::NotifyAsync() {
  if (uv_async_) {
    uv_async_send(uv_async_);
  }
}

}  // namespace uv
