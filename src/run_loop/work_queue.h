#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>

#include "dao/base/config.h"
#include "run_loop/pending_task.h"
#include "run_loop/task_traits.h"

namespace uv {

class TaskQueue;
class WorkQueueSets;

// 与 Chromium base/task/sequence_manager/work_queue.h 对应。
// 保存同一类型（immediate/delayed）已就绪可运行的任务，并注册到
// WorkQueueSets 中参与优先级选择。
class BASE_EXPORT WorkQueue {
 public:
  enum class Type { kImmediate, kDelayed };

  WorkQueue(TaskQueue* task_queue, Type type, TaskPriority priority);
  WorkQueue(const WorkQueue&) = delete;
  WorkQueue& operator=(const WorkQueue&) = delete;
  ~WorkQueue() = default;

  bool Empty() const { return tasks_.empty(); }
  size_t Size() const { return tasks_.size(); }
  Type type() const { return type_; }
  TaskPriority priority() const { return priority_; }
  TaskQueue* task_queue() const { return task_queue_; }

  const PendingTask* GetFrontTask() const;
  int64_t GetFrontEnqueueOrder() const;

  void Push(PendingTask task);
  PendingTask TakeTaskFromWorkQueue();

  // 清空但不通知 WorkQueueSets（仅在管理器关闭时使用）。
  void Clear() { tasks_.clear(); }

  void AssignToWorkQueueSets(WorkQueueSets* sets);
  WorkQueueSets* work_queue_sets() const { return sets_; }

 private:
  TaskQueue* task_queue_;
  Type type_;
  TaskPriority priority_;
  WorkQueueSets* sets_{nullptr};
  std::deque<PendingTask> tasks_;
};

}  // namespace uv
