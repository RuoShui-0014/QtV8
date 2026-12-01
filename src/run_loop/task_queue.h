#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <vector>

#include "dao-base/config.h"
#include "concurrentqueue.h"
#include "run_loop/pending_task.h"
#include "run_loop/task_traits.h"
#include "run_loop/work_queue.h"

namespace uv {

class SequenceManager;

// 与 Chromium base/task/sequence_manager/task_queue_impl.h 对应。
// 每个 TaskQueue 对应一个优先级，内部包含四条队列：
//   immediate_incoming_queue_ : 跨线程投递立即任务（无锁队列）
//   immediate_work_queue_     : 主线程取立即任务
//   delayed_incoming_queue_   : 跨线程投递延迟任务（最小堆 + 锁）
//   delayed_work_queue_       : 主线程取已到期延迟任务
class BASE_EXPORT TaskQueue {
 public:
  TaskQueue(SequenceManager* manager, TaskPriority priority);
  ~TaskQueue();

  TaskPriority priority() const { return priority_; }
  SequenceManager* manager() const { return manager_; }

  // 任何线程可调用。
  void PushImmediateTask(PendingTask task);
  void PushDelayedTask(PendingTask task);

  // 仅主线程（事件循环线程）调用。
  // 当 immediate_work_queue_ 为空时，把 incoming 队列中的任务批量搬入。
  void ReloadEmptyImmediateWorkQueue();
  // 把 delayed_incoming_queue_ 中已到期的任务搬入 delayed_work_queue_。
  void MoveReadyDelayedTasksToWorkQueue(uint64_t now_ms, int64_t enqueue_order);

  // 立即从延迟堆里删除指定 timer_id 的任务（取消定时器时调用）。
  // 这样被取消任务捕获的 callback / persistent 会被立刻释放，而不是等原
  // 截止时间。任何线程可调用；未找到时返回 false。
  bool RemoveDelayedTask(int64_t timer_id);

  WorkQueue* immediate_work_queue() { return &immediate_work_queue_; }
  const WorkQueue* immediate_work_queue() const {
    return &immediate_work_queue_;
  }
  WorkQueue* delayed_work_queue() { return &delayed_work_queue_; }
  const WorkQueue* delayed_work_queue() const { return &delayed_work_queue_; }

  // 最早延迟任务的运行时刻（毫秒）；无则返回 0。任何线程可调用。
  uint64_t GetNextDelayedRunTime() const;

  // 丢弃所有待运行任务（仅在管理器关闭时使用）。
  void ClearAll();

 private:
  struct DelayedIncomingQueue {
    std::mutex mutex;
    std::vector<PendingTask> heap;  // 按 delayed_run_time 升序的最小堆
  };

  SequenceManager* manager_;
  TaskPriority priority_;

  moodycamel::ConcurrentQueue<PendingTask> immediate_incoming_queue_;
  WorkQueue immediate_work_queue_;
  WorkQueue delayed_work_queue_;
  std::unique_ptr<DelayedIncomingQueue> delayed_incoming_;
};

}  // namespace uv
