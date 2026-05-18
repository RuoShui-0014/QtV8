#pragma once

#include <v8-platform.h>

#include <mutex>

#include "absl/container/node_hash_map.h"

namespace qtv8 {

class QtV8Platform final : public v8::Platform {
 public:
  QtV8Platform();
  ~QtV8Platform() override;

  // v8::Platform implementation.
  int NumberOfWorkerThreads() override;
  std::shared_ptr<v8::TaskRunner> GetForegroundTaskRunner(
      v8::Isolate* isolate,
      v8::TaskPriority priority) override;
  void PostTaskOnWorkerThreadImpl(v8::TaskPriority priority,
                                  std::unique_ptr<v8::Task> task,
                                  const v8::SourceLocation& location) override;
  void PostDelayedTaskOnWorkerThreadImpl(
      v8::TaskPriority priority,
      std::unique_ptr<v8::Task> task,
      double delay_in_seconds,
      const v8::SourceLocation& location) override;
  bool IdleTasksEnabled(v8::Isolate* isolate) override;
  std::unique_ptr<v8::JobHandle> CreateJobImpl(
      v8::TaskPriority priority,
      std::unique_ptr<v8::JobTask> job_state,
      const v8::SourceLocation& location) override;
  double MonotonicallyIncreasingTime() override;
  double CurrentClockTimeMillis() override;
  v8::TracingController* GetTracingController() override;
  StackTracePrinter GetStackTracePrinter() override;
  v8::PageAllocator* GetPageAllocator() override;
  v8::ThreadIsolatedAllocator* GetThreadIsolatedAllocator() override;

 private:
  using IsolateRunnerMap =
      absl::node_hash_map<v8::Isolate*, std::shared_ptr<v8::TaskRunner>>;
  std::mutex mutex_;
  IsolateRunnerMap isolate_runner_map_;

  std::unique_ptr<v8::TracingController> tracing_controller_;
  v8::PageAllocator* page_allocator_{nullptr};
};

}  // namespace qtv8
