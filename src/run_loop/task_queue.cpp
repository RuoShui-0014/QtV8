#include "run_loop/task_queue.h"

#include <algorithm>
#include <utility>

namespace uv {

namespace {

struct DelayedHeapCompare {
  // 最小堆：运行时间早的在前；相同时按投递序号（FIFO）。
  bool operator()(const PendingTask& lhs, const PendingTask& rhs) const {
    if (lhs.delayed_run_time != rhs.delayed_run_time) {
      return lhs.delayed_run_time > rhs.delayed_run_time;
    }
    return lhs.post_order > rhs.post_order;
  }
};

}  // namespace

TaskQueue::TaskQueue(SequenceManager* manager, TaskPriority priority)
    : manager_{manager},
      priority_{priority},
      immediate_work_queue_{this, WorkQueue::Type::kImmediate, priority},
      delayed_work_queue_{this, WorkQueue::Type::kDelayed, priority},
      delayed_incoming_{std::make_unique<DelayedIncomingQueue>()} {}

TaskQueue::~TaskQueue() = default;

void TaskQueue::PushImmediateTask(PendingTask task) {
  immediate_incoming_queue_.enqueue(std::move(task));
}

void TaskQueue::PushDelayedTask(PendingTask task) {
  std::lock_guard lock{delayed_incoming_->mutex};
  delayed_incoming_->heap.push_back(std::move(task));
  std::push_heap(delayed_incoming_->heap.begin(), delayed_incoming_->heap.end(),
                 DelayedHeapCompare{});
}

void TaskQueue::ReloadEmptyImmediateWorkQueue() {
  if (!immediate_work_queue_.Empty()) {
    return;
  }
  PendingTask task;
  while (immediate_incoming_queue_.try_dequeue(task)) {
    immediate_work_queue_.Push(std::move(task));
  }
}

void TaskQueue::MoveReadyDelayedTasksToWorkQueue(uint64_t now_ms,
                                                 int64_t enqueue_order) {
  std::vector<PendingTask> ready_tasks;
  {
    std::lock_guard lock{delayed_incoming_->mutex};
    auto& heap = delayed_incoming_->heap;
    while (!heap.empty() && heap.front().delayed_run_time <= now_ms) {
      std::pop_heap(heap.begin(), heap.end(), DelayedHeapCompare{});
      PendingTask task = std::move(heap.back());
      heap.pop_back();
      if (task.cancel_token &&
          task.cancel_token->load(std::memory_order_relaxed)) {
        continue;  // 已取消，丢弃。
      }
      ready_tasks.push_back(std::move(task));
    }
  }
  for (auto& task : ready_tasks) {
    task.enqueue_order = enqueue_order;
    delayed_work_queue_.Push(std::move(task));
  }
}

uint64_t TaskQueue::GetNextDelayedRunTime() const {
  std::lock_guard lock{delayed_incoming_->mutex};
  return delayed_incoming_->heap.empty()
             ? 0
             : delayed_incoming_->heap.front().delayed_run_time;
}

bool TaskQueue::RemoveDelayedTask(int64_t timer_id) {
  std::lock_guard lock{delayed_incoming_->mutex};
  auto& heap = delayed_incoming_->heap;
  const auto it = std::find_if(
      heap.begin(), heap.end(),
      [timer_id](const PendingTask& task) { return task.timer_id == timer_id; });
  if (it == heap.end()) {
    return false;
  }
  // 从二叉堆中删除任意元素：用末尾元素覆盖后重新建堆（O(n)，取消是低频操作）。
  *it = std::move(heap.back());
  heap.pop_back();
  std::make_heap(heap.begin(), heap.end(), DelayedHeapCompare{});
  return true;
}

void TaskQueue::ClearAll() {
  {
    std::lock_guard lock{delayed_incoming_->mutex};
    delayed_incoming_->heap.clear();
  }
  PendingTask task;
  while (immediate_incoming_queue_.try_dequeue(task)) {
  }
  immediate_work_queue_.Clear();
  delayed_work_queue_.Clear();
}

}  // namespace uv
