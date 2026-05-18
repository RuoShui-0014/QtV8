#pragma once

#include <v8.h>

#include <QEventLoop>
#include <atomic>
#include <condition_variable>

#include "src/base/safe_ptr.h"
#include "src/module/inspector/inspector_agent.h"

namespace qtv8 {

class IsolateHandle;
class InspectorAgent;
class QtV8GUI;
class QtConsoleDelegate;

class ScriptTask : public v8::Task {
 public:
  ScriptTask(v8::Isolate* isolate,
             v8::Local<v8::Context> context,
             const QString& source);
  ~ScriptTask() override;

  void Run() override;

 private:
  v8::Isolate* isolate_;
  v8::Global<v8::Context> context_;
  QString source_;
};

enum V8TaskPriority { Interrupt = 1, Microtask = 0, Macrotask = -1 };

class V8DebugRunner : public QEventLoop {
  v8::Isolate* isolate_{nullptr};
  InspectorAgent* inspector_agent_{nullptr};

  Q_OBJECT
 public:
  explicit V8DebugRunner(v8::Isolate* isolate, InspectorAgent* inspector_agent);
  ~V8DebugRunner() override;

  void PostTask(V8TaskPriority priority, std::unique_ptr<v8::Task> task);
  bool event(QEvent* event) override;
};

class V8Runner : public QEventLoop {
  dao::base::SafePtr<QtV8GUI> gui_;
  v8::Isolate* isolate_{nullptr};
  std::shared_ptr<IsolateHandle> isolate_handle_;
  std::unique_ptr<QtConsoleDelegate> console_delegate_;
  std::unique_ptr<InspectorAgent> inspector_agent_;

  std::atomic<bool> quit_{false}, debug_{false};

  Q_OBJECT
 public:
  explicit V8Runner(QtV8GUI* gui);
  ~V8Runner() override;

  [[nodiscard]] IsolateHandle* GetHandle() const;
  QtV8GUI* GetUI() const;

  void Init();
  void RunLoop();
  void End();

  void PostTask(V8TaskPriority priority, std::unique_ptr<v8::Task> task);
  void EnableDebug();
  void TerminateExecution();

  bool event(QEvent* event) override;

 signals:
  void SignalClear();
  void SignalDebug();

 public slots:
  void SlotRunCode(const QString& code);
  void SlotDebug();
  void SlotQuit();
};

}  // namespace qtv8
