#pragma once

#include <cstddef>
#include <vector>

#include "dao/base/config.h"
#include "run_loop/task_traits.h"

namespace uv {

class WorkQueue;

// 与 Chromium base/task/sequence_manager/work_queue_sets.h 对应。
// 每个优先级维护一个"有工作的工作队列"集合。由于本实现中每个优先级只有
// 一个 TaskQueue（含 immediate/delayed 两个 WorkQueue），每个集合至多两个
// 元素，用线性扫描取队头最老者即可（等价于 Chromium 中每个优先级的最小堆）。
class BASE_EXPORT WorkQueueSets {
 public:
  class Observer {
   public:
    virtual ~Observer() = default;
    virtual void WorkQueueSetBecameEmpty(size_t set_index) = 0;
    virtual void WorkQueueSetBecameNonEmpty(size_t set_index) = 0;
  };

  explicit WorkQueueSets(Observer* observer);
  ~WorkQueueSets() = default;

  // 注册一个工作队列（仅记录，队列有工作后才进入对应优先级集合）。
  void AddQueue(WorkQueue* queue);
  void RemoveQueue(WorkQueue* queue);

  // 由 WorkQueue 调用。
  void OnTaskPushedToEmptyQueue(WorkQueue* queue);
  void OnPopMinQueueInSet(WorkQueue* queue);

  bool IsSetEmpty(TaskPriority priority) const;
  // 返回该优先级下队头任务最老的工作队列；无则返回 nullptr。
  WorkQueue* GetOldestQueueInSet(TaskPriority priority) const;

 private:
  static size_t ToIndex(TaskPriority priority) {
    return static_cast<size_t>(priority);
  }

  Observer* observer_;
  std::vector<std::vector<WorkQueue*>> sets_;
};

}  // namespace uv
