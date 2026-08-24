#include "run_loop/work_queue.h"

#include <limits>
#include <utility>

#include "run_loop/work_queue_sets.h"

namespace uv {

WorkQueue::WorkQueue(TaskQueue* task_queue, Type type, TaskPriority priority)
    : task_queue_{task_queue}, type_{type}, priority_{priority} {}

const PendingTask* WorkQueue::GetFrontTask() const {
  return tasks_.empty() ? nullptr : &tasks_.front();
}

int64_t WorkQueue::GetFrontEnqueueOrder() const {
  return tasks_.empty() ? std::numeric_limits<int64_t>::max()
                        : tasks_.front().enqueue_order;
}

void WorkQueue::Push(PendingTask task) {
  const bool was_empty = tasks_.empty();
  tasks_.push_back(std::move(task));
  // 队列从空变为非空时通知 WorkQueueSets，使其进入对应优先级的集合。
  if (was_empty && sets_) {
    sets_->OnTaskPushedToEmptyQueue(this);
  }
}

PendingTask WorkQueue::TakeTaskFromWorkQueue() {
  PendingTask task = std::move(tasks_.front());
  tasks_.pop_front();
  if (sets_) {
    sets_->OnPopMinQueueInSet(this);
  }
  return task;
}

void WorkQueue::AssignToWorkQueueSets(WorkQueueSets* sets) {
  sets_ = sets;
}

}  // namespace uv
