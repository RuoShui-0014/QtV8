#include "src/module/qt_task_runner.h"

#include <qcoreapplication.h>

#include "src/gui/v8_runner.h"

namespace qtv8 {

QtV8TaskRunner::QtV8TaskRunner(v8::Isolate* isolate, V8Runner* v8_runner)
    : isolate_{isolate}, v8_runner_{v8_runner} {}

QtV8TaskRunner::~QtV8TaskRunner() = default;

bool QtV8TaskRunner::IdleTasksEnabled() {
  return true;
}

bool QtV8TaskRunner::NonNestableTasksEnabled() const {
  return true;
}

void QtV8TaskRunner::PostTaskImpl(std::unique_ptr<v8::Task> task,
                                  const v8::SourceLocation& location) {
  QCoreApplication::postEvent(v8_runner_,
                              new QtV8MacroTask{isolate_, std::move(task)},
                              Qt::EventPriority::HighEventPriority);
}

void QtV8TaskRunner::PostDelayedTaskImpl(std::unique_ptr<v8::Task> task,
                                         double delay_in_seconds,
                                         const v8::SourceLocation& location) {}

void QtV8TaskRunner::PostIdleTaskImpl(std::unique_ptr<v8::IdleTask> task,
                                      const v8::SourceLocation& location) {
  QCoreApplication::postEvent(v8_runner_,
                              new QtV8IdleTask{isolate_, std::move(task)},
                              Qt::EventPriority::LowEventPriority);
}

void QtV8TaskRunner::PostNonNestableTaskImpl(
    std::unique_ptr<v8::Task> task,
    const v8::SourceLocation& location) {}

void QtV8TaskRunner::PostNonNestableDelayedTaskImpl(
    std::unique_ptr<v8::Task> task,
    double delay_in_seconds,
    const v8::SourceLocation& location) {}

}  // namespace qtv8
