#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

#include "dao-base/config.h"
#include "run_loop/task_traits.h"
#include "run_loop/work_queue_sets.h"

namespace uv {

class TaskQueue;
class WorkQueue;

// 与 Chromium base/task/sequence_manager/task_queue_selector.h 对应。
// 负责任务优先级选择：跟踪"有可运行任务的优先级"（位图），在最高优先级内
// 选择队头任务最老的工作队列；同时处理 delayed 任务饿死 immediate 任务的情况。
class BASE_EXPORT TaskQueueSelector : public WorkQueueSets::Observer {
 public:
  TaskQueueSelector();
  ~TaskQueueSelector() override;

  void AddTaskQueue(TaskQueue* queue);
  void RemoveTaskQueue(TaskQueue* queue);

  // 选择下一个要服务的工作队列；没有可运行任务时返回 nullptr。
  WorkQueue* SelectWorkQueueToService();
  void DidRunTask(WorkQueue* queue);

  std::optional<TaskPriority> GetHighestPendingPriority() const;

  // WorkQueueSets::Observer:
  void WorkQueueSetBecameEmpty(size_t set_index) override;
  void WorkQueueSetBecameNonEmpty(size_t set_index) override;

 private:
  WorkQueue* ChooseWithPriority(TaskPriority priority);

  // 每个优先级"是否有可运行工作"的位图，用于 O(1) 获取最高活跃优先级。
  class ActivePriorityTracker {
   public:
    bool HasActivePriority() const { return active_priorities_ != 0; }
    void SetActive(TaskPriority priority, bool active);
    TaskPriority HighestActivePriority() const;

   private:
    uint32_t active_priorities_{0};
  };

  ActivePriorityTracker active_priority_tracker_;
  std::vector<int> non_empty_set_counts_;
  WorkQueueSets delayed_work_queue_sets_;
  WorkQueueSets immediate_work_queue_sets_;
  int immediate_starvation_count_{0};
};

}  // namespace uv
