#pragma once

#include <concepts>
#include <memory>
#include <utility>

#include "base/callback.h"

namespace uv {

class Task {
 public:
  Task() = default;
  virtual ~Task() = default;

  virtual void Run() = 0;
};

// 可被投递到 TaskRunner 的任务类型：uv::Task 的 unique_ptr 或可直接调用的回调。
template <typename T>
concept TaskLike = std::convertible_to<T, std::unique_ptr<uv::Task>> ||
                   std::convertible_to<T, base::Callback<void()>>;

inline base::Callback<void()> ToCallback(TaskLike auto task) {
  if constexpr (std::invocable<decltype(task)&>) {
    return base::Callback<void()>(std::move(task));
  } else {
    return base::Callback<void()>(
        [t = std::move(task)]() mutable { t->Run(); });
  }
}

}  // namespace uv
