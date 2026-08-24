#include "run_loop/work_queue_sets.h"

#include <algorithm>
#include <limits>

#include "run_loop/work_queue.h"

namespace uv {

WorkQueueSets::WorkQueueSets(Observer* observer)
    : observer_{observer}, sets_(kTaskPriorityCount) {}

void WorkQueueSets::AddQueue(WorkQueue* queue) {
  queue->AssignToWorkQueueSets(this);
}

void WorkQueueSets::RemoveQueue(WorkQueue* queue) {
  auto& set = sets_[ToIndex(queue->priority())];
  const auto it = std::find(set.begin(), set.end(), queue);
  if (it != set.end()) {
    set.erase(it);
    if (set.empty()) {
      observer_->WorkQueueSetBecameEmpty(ToIndex(queue->priority()));
    }
  }
}

void WorkQueueSets::OnTaskPushedToEmptyQueue(WorkQueue* queue) {
  const size_t index = ToIndex(queue->priority());
  auto& set = sets_[index];
  const bool was_empty = set.empty();
  set.push_back(queue);
  if (was_empty) {
    observer_->WorkQueueSetBecameNonEmpty(index);
  }
}

void WorkQueueSets::OnPopMinQueueInSet(WorkQueue* queue) {
  const size_t index = ToIndex(queue->priority());
  auto& set = sets_[index];
  if (queue->Empty()) {
    const auto it = std::find(set.begin(), set.end(), queue);
    if (it != set.end()) {
      set.erase(it);
    }
    if (set.empty()) {
      observer_->WorkQueueSetBecameEmpty(index);
    }
  }
  // 队列非空时队头已变化，GetOldestQueueInSet 的线性扫描会自行取到最新队头。
}

bool WorkQueueSets::IsSetEmpty(TaskPriority priority) const {
  return sets_[ToIndex(priority)].empty();
}

WorkQueue* WorkQueueSets::GetOldestQueueInSet(TaskPriority priority) const {
  const auto& set = sets_[ToIndex(priority)];
  WorkQueue* best = nullptr;
  int64_t best_order = std::numeric_limits<int64_t>::max();
  for (WorkQueue* queue : set) {
    const int64_t order = queue->GetFrontEnqueueOrder();
    if (order < best_order) {
      best = queue;
      best_order = order;
    }
  }
  return best;
}

}  // namespace uv
