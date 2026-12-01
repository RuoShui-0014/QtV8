#pragma once

#include <cstdint>
#include <utility>

#include "dao-base/config.h"
#include "dao-base/ref_counter.h"
#include "run_loop/sequence_manager.h"
#include "run_loop/task.h"
#include "run_loop/task_traits.h"
#include "run_loop/thread_pool.h"
#include "uv.h"

namespace uv {

class Task;

class BASE_EXPORT TaskRunner final
    : public dao::base::ThreadSafeRefCounter<TaskRunner> {
  uv_loop_t* uv_loop_{};
  uv_async_t* uv_async_{};
  dao::base::RefCounter<SequenceManager> sequence_manager_;

 public:
  // 注意：枚举值需与 v8::TaskPriority 数值保持一致（外部有直接 cast）。
  enum Priority : uint8_t { kLow, kNormal, kHigh };

  explicit TaskRunner(
      uv_loop_t* uv_loop,
      uv_async_t* uv_async,
      const dao::base::RefCounter<SequenceManager>& sequence_manager);
  ~TaskRunner();

  uv_loop_t* GetHandle() const { return uv_loop_; }

  void PostTask(TaskLike auto task, const Priority priority);
  int64_t PostTimeoutTask(TaskLike auto task, uint64_t delay);
  int64_t PostIntervalTask(TaskLike auto task, uint64_t delay);

  void CancelTimer(int64_t timer_id);

  void PostTaskToThreadPool(TaskLike auto thread_pool_task,
                            TaskLike auto callback_task);

 private:
  static TaskPriority ToTaskPriority(Priority priority) {
    switch (priority) {
      case kHigh:
        return TaskPriority::kUserBlocking;
      case kNormal:
        return TaskPriority::kUserVisible;
      case kLow:
      default:
        return TaskPriority::kBestEffort;
    }
  }
};

void TaskRunner::PostTask(TaskLike auto task, const Priority priority) {
  if constexpr (requires { !task; }) {
    if (!task) {
      return;
    }
  }
  sequence_manager_->PostTask(ToTaskPriority(priority),
                              ToCallback(std::move(task)));
}

int64_t TaskRunner::PostTimeoutTask(TaskLike auto task, uint64_t delay) {
  if constexpr (requires { !task; }) {
    if (!task) {
      return -1;
    }
  }
  return sequence_manager_->PostDelayedTask(ToTaskPriority(kNormal), delay,
                                            ToCallback(std::move(task)),
                                            /*is_interval=*/false);
}

int64_t TaskRunner::PostIntervalTask(TaskLike auto task, uint64_t delay) {
  if constexpr (requires { !task; }) {
    if (!task) {
      return -1;
    }
  }
  return sequence_manager_->PostDelayedTask(ToTaskPriority(kNormal), delay,
                                            ToCallback(std::move(task)),
                                            /*is_interval=*/true);
}

void TaskRunner::PostTaskToThreadPool(TaskLike auto thread_pool_task,
                                      TaskLike auto callback_task) {
  if constexpr (requires { !thread_pool_task; }) {
    if (!thread_pool_task) {
      return;
    }
  }
  ThreadPool::GetInstance().PostTask(uv_loop_,
                                     ToCallback(std::move(thread_pool_task)),
                                     ToCallback(std::move(callback_task)));
}

}  // namespace uv
