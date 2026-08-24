#pragma once

#include <v8.h>

#include "base/ref_counter.h"
#include "run_loop/task_runner.h"

namespace uv {
class TaskRunner;
}

namespace embd {

class V8ForegroundTaskRunner final : public v8::TaskRunner {
  v8::Isolate* isolate_{};
  base::RefCounter<uv::TaskRunner> task_runner_;
  const v8::TaskPriority priority_;

 public:
  V8ForegroundTaskRunner(v8::Isolate* isolate,
                         const base::RefCounter<uv::TaskRunner>& task_runner,
                         const v8::TaskPriority priority);
  ~V8ForegroundTaskRunner() override;

  // v8::TaskRunner implementation.
  bool IdleTasksEnabled() override;
  bool NonNestableTasksEnabled() const override;
  bool NonNestableDelayedTasksEnabled() const override;

 protected:
  // v8::TaskRunner implementation.
  void PostTaskImpl(std::unique_ptr<v8::Task> task,
                    const v8::SourceLocation& location) override;
  void PostDelayedTaskImpl(std::unique_ptr<v8::Task> task,
                           double delay_in_seconds,
                           const v8::SourceLocation& location) override;
  void PostIdleTaskImpl(std::unique_ptr<v8::IdleTask> task,
                        const v8::SourceLocation& location) override;
  void PostNonNestableTaskImpl(std::unique_ptr<v8::Task> task,
                               const v8::SourceLocation& location) override;
  void PostNonNestableDelayedTaskImpl(
      std::unique_ptr<v8::Task> task,
      double delay_in_seconds,
      const v8::SourceLocation& location) override;
};

}  // namespace embd
