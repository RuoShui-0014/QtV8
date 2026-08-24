#pragma once

#include <cstddef>
#include <cstdint>

namespace uv {

// 与 Chromium base/task/common/task_traits.h 中的优先级语义保持一致。
// 数值越小优先级越高（越先被 TaskQueueSelector 选择）。
enum class TaskPriority : uint8_t {
  kUserBlocking = 0,  // 对应原 TaskRunner::kHigh
  kUserVisible = 1,   // 对应原 TaskRunner::kNormal
  kBestEffort = 2,    // 对应原 TaskRunner::kLow
};

inline constexpr size_t kTaskPriorityCount = 3;

inline constexpr size_t TaskPriorityToIndex(TaskPriority priority) {
  return static_cast<size_t>(priority);
}

}  // namespace uv
