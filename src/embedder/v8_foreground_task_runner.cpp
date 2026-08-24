#include "embedder/v8_foreground_task_runner.h"

#include <memory>

#include "run_loop/task_runner.h"
#include "v8-platform.h"

namespace embd {

V8ForegroundTaskRunner::V8ForegroundTaskRunner(
    v8::Isolate* isolate,
    const base::RefCounter<uv::TaskRunner>& task_runner,
    const v8::TaskPriority priority)
    : isolate_{isolate}, task_runner_{task_runner}, priority_{priority} {}

V8ForegroundTaskRunner ::~V8ForegroundTaskRunner() = default;

// v8::TaskRunner implementation.
bool V8ForegroundTaskRunner::IdleTasksEnabled() {
  return false;
}

bool V8ForegroundTaskRunner::NonNestableTasksEnabled() const {
  return true;
}

bool V8ForegroundTaskRunner::NonNestableDelayedTasksEnabled() const {
  return false;
}

// v8::TaskRunner implementation.
void V8ForegroundTaskRunner::PostTaskImpl(std::unique_ptr<v8::Task> task,
                                          const v8::SourceLocation& location) {
  task_runner_->PostTask([task = std::move(task)]() { task->Run(); },
                         static_cast<uv::TaskRunner::Priority>(priority_));
}

void V8ForegroundTaskRunner::PostDelayedTaskImpl(
    std::unique_ptr<v8::Task> task,
    double delay_in_seconds,
    const v8::SourceLocation& location) {
  task_runner_->PostTimeoutTask([task = std::move(task)]() { task->Run(); },
                                delay_in_seconds * 1000);
}

void V8ForegroundTaskRunner::PostIdleTaskImpl(
    std::unique_ptr<v8::IdleTask> task,
    const v8::SourceLocation& location) {
  task_runner_->PostTask([task = std::move(task)]() {},
                         static_cast<uv::TaskRunner::Priority>(priority_));
}

void V8ForegroundTaskRunner::PostNonNestableTaskImpl(
    std::unique_ptr<v8::Task> task,
    const v8::SourceLocation& location) {
  task_runner_->PostTask([task = std::move(task)]() { task->Run(); },
                         static_cast<uv::TaskRunner::Priority>(priority_));
}

void V8ForegroundTaskRunner::PostNonNestableDelayedTaskImpl(
    std::unique_ptr<v8::Task> task,
    double delay_in_seconds,
    const v8::SourceLocation& location) {
  task_runner_->PostTimeoutTask([task = std::move(task)]() { task->Run(); },
                                delay_in_seconds * 1000);
}

}  // namespace embd
