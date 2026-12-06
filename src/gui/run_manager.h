#pragma once

#include <v8.h>

#include <QEventLoop>
#include <atomic>
#include <mutex>

#include "dao/base/raw_ptr.h"
#include "dao/base/ref_counter.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"
#include "v8_embedded/inspector_agent.h"


namespace qtv8 {

class IsolateHandle;
class InspectorAgent;
class QtV8GUI;
class QtConsoleDelegate;

class RunManager {
  dao::base::RawPtr<QtV8GUI> gui_;
  dao::base::RefCounter<uv::RunLoop> run_loop_;
  v8::Isolate* isolate_{};
  // 保护 isolate_ 的置空与 TerminateExecution() 的跨线程调用：
  // RunLoop 线程在 End() 里销毁 isolate，GUI 线程的 ~QtV8Thread() 仍可能
  // 调用 TerminateExecution()，必须避免访问已销毁的 isolate。
  std::mutex isolate_mutex_;
  dao::base::RefCounter<IsolateHandle> isolate_handle_;
  std::unique_ptr<QtConsoleDelegate> console_delegate_;
  mutable std::mutex agent_mutex_;
  std::unique_ptr<embd::InspectorAgent> inspector_agent_;
  std::atomic_bool debug_{false};

 public:
  explicit RunManager(QtV8GUI* gui);
  ~RunManager();

  QtV8GUI* GetUI() const;
  v8::Isolate* GetIsolate() const { return isolate_; }
  dao::base::RefCounter<IsolateHandle> GetHandle() const;
  dao::base::RefCounter<uv::TaskRunner> GetTaskRunner();
  dao::base::RefCounter<uv::TaskRunner> CreateTaskRunner();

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
