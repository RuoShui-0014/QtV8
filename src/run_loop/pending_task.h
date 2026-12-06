#pragma once

#include <atomic>
#include <cstdint>
#include <memory>

#include "dao/base/callback.h"
#include "run_loop/task_traits.h"

namespace uv {

// 与 Chromium base/task/sequence_manager/task.h 中的 Task 对应：
// 一个已被投递、等待运行的任务。
struct PendingTask {
  // 普通任务回调（move-only）。
  dao::base::Callback<void()> callback;

  // 定时器（interval）任务共享回调：interval 任务需要重复投递，因此用
  // shared_ptr 包装同一回调，以便在每次触发后再次调度。
  std::shared_ptr<dao::base::Callback<void()>> interval_callback;

  TaskPriority priority{TaskPriority::kUserVisible};
  // 入队序号：immediate 任务在投递时分配；delayed 任务在移入 work queue
  // 时统一分配（一组 delayed 任务共享同一个序号，与 Chromium 一致）。
  int64_t enqueue_order{0};
  // 投递序号：延迟堆中运行时间相同时的 FIFO 次序。
  int64_t post_order{0};
  // 期望运行时刻（毫秒时间戳）。0 表示立即运行。
  uint64_t delayed_run_time{0};

  int64_t timer_id{-1};
  bool is_interval{false};
  // 取消令牌：CancelTimer 置 true；取任务时若为 true 则丢弃。
  std::shared_ptr<std::atomic_bool> cancel_token;
};

}  // namespace uv
