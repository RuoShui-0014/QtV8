#include "run_loop/task_queue_selector.h"

#include <bit>
#include <cstddef>

#include "run_loop/task_queue.h"
#include "run_loop/work_queue.h"

namespace uv {

namespace {

// 与 Chromium 一致：允许 delayed 任务连续运行的数量上限，超过后强制选择
// 同优先级的 immediate 任务，避免 delayed 任务饿死 immediate 任务。
constexpr int kMaxDelayedStarvationTasks = 3;

}  // namespace

TaskQueueSelector::TaskQueueSelector()
    : non_empty_set_counts_(kTaskPriorityCount, 0),
      delayed_work_queue_sets_(this),
      immediate_work_queue_sets_(this) {}

TaskQueueSelector::~TaskQueueSelector() = default;

void TaskQueueSelector::AddTaskQueue(TaskQueue* queue) {
  immediate_work_queue_sets_.AddQueue(queue->immediate_work_queue());
  delayed_work_queue_sets_.AddQueue(queue->delayed_work_queue());
}

void TaskQueueSelector::RemoveTaskQueue(TaskQueue* queue) {
  immediate_work_queue_sets_.RemoveQueue(queue->immediate_work_queue());
  delayed_work_queue_sets_.RemoveQueue(queue->delayed_work_queue());
}

WorkQueue* TaskQueueSelector::SelectWorkQueueToService() {
  const auto priority = GetHighestPendingPriority();
  if (!priority) {
    return nullptr;
  }

  WorkQueue* queue = ChooseWithPriority(*priority);
  // 与 Chromium 一致：若选择的是 delayed 任务而同优先级存在 immediate 任务，
  // 累加饿死计数；否则清零。
  if (queue && queue->type() == WorkQueue::Type::kDelayed &&
      !immediate_work_queue_sets_.IsSetEmpty(*priority)) {
    ++immediate_starvation_count_;
  } else {
    immediate_starvation_count_ = 0;
  }
  return queue;
}

void TaskQueueSelector::DidRunTask(WorkQueue* /*queue*/) {
  // 本实现中工作队列在 TakeTaskFromWorkQueue 时已同步更新集合，无需额外处理。
}

std::optional<TaskPriority> TaskQueueSelector::GetHighestPendingPriority()
    const {
  if (!active_priority_tracker_.HasActivePriority()) {
    return std::nullopt;
  }
  return active_priority_tracker_.HighestActivePriority();
}

WorkQueue* TaskQueueSelector::ChooseWithPriority(TaskPriority priority) {
  // delayed 任务连续运行过多会饿死同优先级的 immediate 任务，此时强制选择
  // immediate 队列（与 Chromium kMaxDelayedStarvationTasks 一致）。
  if (immediate_starvation_count_ >= kMaxDelayedStarvationTasks) {
    if (WorkQueue* queue =
            immediate_work_queue_sets_.GetOldestQueueInSet(priority)) {
      return queue;
    }
    return delayed_work_queue_sets_.GetOldestQueueInSet(priority);
  }

  WorkQueue* immediate =
      immediate_work_queue_sets_.GetOldestQueueInSet(priority);
  WorkQueue* delayed = delayed_work_queue_sets_.GetOldestQueueInSet(priority);
  if (!immediate) {
    return delayed;
  }
  if (!delayed) {
    return immediate;
  }
  // 同优先级下选择队头任务更早入队的工作队列。
  return immediate->GetFrontEnqueueOrder() <= delayed->GetFrontEnqueueOrder()
             ? immediate
             : delayed;
}

void TaskQueueSelector::WorkQueueSetBecameNonEmpty(size_t set_index) {
  if (non_empty_set_counts_[set_index]++ == 0) {
    active_priority_tracker_.SetActive(static_cast<TaskPriority>(set_index),
                                       true);
  }
}

void TaskQueueSelector::WorkQueueSetBecameEmpty(size_t set_index) {
  if (--non_empty_set_counts_[set_index] == 0) {
    active_priority_tracker_.SetActive(static_cast<TaskPriority>(set_index),
                                       false);
  }
}

void TaskQueueSelector::ActivePriorityTracker::SetActive(TaskPriority priority,
                                                         bool active) {
  const size_t bit = static_cast<size_t>(priority);
  if (active) {
    active_priorities_ |= (uint32_t{1} << bit);
  } else {
    active_priorities_ &= ~(uint32_t{1} << bit);
  }
}

TaskPriority TaskQueueSelector::ActivePriorityTracker::HighestActivePriority()
    const {
  return static_cast<TaskPriority>(std::countr_zero(active_priorities_));
}

}  // namespace uv
