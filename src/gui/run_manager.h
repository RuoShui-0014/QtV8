#pragma once

#include <v8.h>

#include <QEventLoop>
#include <atomic>

#include "base/raw_ptr.h"
#include "base/ref_counter.h"
#include "embedder/inspector_agent.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"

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

class RunManager {
  base::RawPtr<QtV8GUI> gui_;
  uv::RunLoop run_loop_;
  v8::Isolate* isolate_{};
  base::RefCounter<IsolateHandle> isolate_handle_;
  std::unique_ptr<QtConsoleDelegate> console_delegate_;
  std::unique_ptr<embd::InspectorAgent> inspector_agent_;
  std::atomic_bool debug_{false};

 public:
  explicit RunManager(QtV8GUI* gui);
  ~RunManager();

  QtV8GUI* GetUI() const;
  v8::Isolate* GetIsolate() const { return isolate_; }
  base::RefCounter<IsolateHandle> GetHandle() const;
  base::RefCounter<uv::TaskRunner> GetTaskRunner();
  base::RefCounter<uv::TaskRunner> CreateTaskRunner();

  void Init();
  void RunLoop();
  void End();

  void RunCode(const QString& code);
  void EnableDebug();
  void DisableDebug();
  bool IsDebuging();

  void TerminateExecution();
  void Quit();
};

}  // namespace qtv8
