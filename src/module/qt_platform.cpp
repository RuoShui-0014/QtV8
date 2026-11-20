#include "module/qt_platform.h"

#include <include/libplatform/v8-tracing.h>
#include <libplatform.h>

#include <QDateTime>
#include <QThreadPool>

#include "v8_embedded/v8_per_isolate_data.h"

namespace qtv8 {

QtV8Platform::QtV8Platform() {
  tracing_controller_ = std::make_unique<v8::TracingController>();
}
QtV8Platform::~QtV8Platform() = default;

int QtV8Platform::NumberOfWorkerThreads() {
  return QThreadPool::globalInstance()->activeThreadCount();
}

std::shared_ptr<v8::TaskRunner> QtV8Platform::GetForegroundTaskRunner(
    v8::Isolate* isolate,
    v8::TaskPriority priority) {
  const embd::V8PerIsolateData* v8_per_isolate_data{
      embd::V8PerIsolateData::From(isolate)};
  if (v8_per_isolate_data) {
    return v8_per_isolate_data->GetV8TaskRunner(priority);
  }
  return {};
}

void QtV8Platform::PostTaskOnWorkerThreadImpl(
    v8::TaskPriority priority,
    std::unique_ptr<v8::Task> task,
    const v8::SourceLocation& location) {
  auto* thread_pool{QThreadPool::globalInstance()};
  thread_pool->start([task = std::move(task)] { task->Run(); });
}

void QtV8Platform::PostDelayedTaskOnWorkerThreadImpl(
    v8::TaskPriority priority,
    std::unique_ptr<v8::Task> task,
    double delay_in_seconds,
    const v8::SourceLocation& location) {
  auto* thread_pool{QThreadPool::globalInstance()};
}

bool QtV8Platform::IdleTasksEnabled(v8::Isolate* isolate) {
  const embd::V8PerIsolateData* v8_per_isolate_data{
      embd::V8PerIsolateData::From(isolate)};
  if (v8_per_isolate_data) {
    return v8_per_isolate_data->GetV8TaskRunner(v8::TaskPriority::kBestEffort)
        ->IdleTasksEnabled();
  }
  return false;
}

std::unique_ptr<v8::JobHandle> QtV8Platform::CreateJobImpl(
    v8::TaskPriority priority,
    std::unique_ptr<v8::JobTask> job_state,
    const v8::SourceLocation& location) {
  return v8::platform::NewDefaultJobHandle(this, priority, std::move(job_state),
                                           NumberOfWorkerThreads());
}

double QtV8Platform::MonotonicallyIncreasingTime() {
  static auto start{std::chrono::high_resolution_clock::now()};
  const auto now{std::chrono::high_resolution_clock::now()};
  return std::chrono::duration<double>(now - start).count();
}

double QtV8Platform::CurrentClockTimeMillis() {
  return QDateTime::currentMSecsSinceEpoch();
}

v8::TracingController* QtV8Platform::GetTracingController() {
  return tracing_controller_.get();
}

v8::Platform::StackTracePrinter QtV8Platform::GetStackTracePrinter() {
  return nullptr;
}

v8::PageAllocator* QtV8Platform::GetPageAllocator() {
  return page_allocator_;
}

v8::ThreadIsolatedAllocator* QtV8Platform::GetThreadIsolatedAllocator() {
  return nullptr;
}

}  // namespace qtv8
