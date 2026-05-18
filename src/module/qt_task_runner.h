#pragma once

#include <v8.h>

#include <QEvent>
#include <queue>

namespace qtv8 {

class V8Runner;

class QtV8TaskRunner final : public v8::TaskRunner {
  v8::Isolate* isolate_{nullptr};
  V8Runner* v8_runner_{nullptr};

 public:
  enum TaskType {
    kMacro = static_cast<QEvent::Type>(QEvent::User + 1),
    kMicro = static_cast<QEvent::Type>(QEvent::User + 2),
    kIdle = static_cast<QEvent::Type>(QEvent::User + 3),
  };

  explicit QtV8TaskRunner(v8::Isolate* isolate, V8Runner* v8_runner);
  ~QtV8TaskRunner() override;

  bool FlushTaskQueue();
  void WaitForTasksToRun();

  // v8::TaskRunner implementation.
  bool IdleTasksEnabled() override;
  bool NonNestableTasksEnabled() const override;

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

class QtV8MacroTask : public QEvent {
  v8::Isolate* isolate_{nullptr};
  std::unique_ptr<v8::Task> task_;

 public:
  explicit QtV8MacroTask(v8::Isolate* isolate, std::unique_ptr<v8::Task> task)
      : QEvent{static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kMacro)},
        isolate_{isolate},
        task_{std::move(task)} {}
  ~QtV8MacroTask() override = default;

  void Run() const {
    // 先处理已完成的微任务
    isolate_->PerformMicrotaskCheckpoint();

    // 再执行宏任务
    task_->Run();
  }
};

class QtV8MicroTask : public QEvent {
  v8::Isolate* isolate_{nullptr};
  std::unique_ptr<v8::Task> task_;

 public:
  explicit QtV8MicroTask(v8::Isolate* isolate, std::unique_ptr<v8::Task> task)
      : QEvent{static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kMicro)},
        isolate_{isolate},
        task_{std::move(task)} {}
  ~QtV8MicroTask() override = default;

  void Run() const {
    // 直接执行微任务
    task_->Run();
  }
};

class QtV8IdleTask : public QEvent {
  v8::Isolate* isolate_{nullptr};
  std::unique_ptr<v8::IdleTask> task_;

public:
  explicit QtV8IdleTask(v8::Isolate* isolate, std::unique_ptr<v8::IdleTask> task)
      : QEvent{static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kIdle)},
        isolate_{isolate},
        task_{std::move(task)} {}
  ~QtV8IdleTask() override = default;

  void Run() const {
    // 直接执行微任务
    task_->Run(0.1);
  }
};

}  // namespace qtv8
