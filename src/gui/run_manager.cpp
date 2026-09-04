#include "gui/run_manager.h"

#include <qcoreapplication.h>
#include <src/debug/debug-interface.h>
#include <ui_QtV8GUI.h>

#include <QTimer>
#include <atomic>

#include "base/ref_counter.h"
#include "embedder/inspector_agent.h"
#include "embedder/v8_binding.h"
#include "embedder/v8_get_set_value.h"
#include "gui/QtV8GUI.h"
#include "gui/qt_console_delegate.h"
#include "interface/dao.h"
#include "module/context_handle.h"
#include "module/initializer.h"
#include "module/isolate_handle.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"
#include "spdlog/spdlog.h"

namespace qtv8 {

RunManager::RunManager(QtV8GUI* gui) : gui_{gui} {}

RunManager::~RunManager() {}

void RunManager::Init() {
  run_loop_ = base::RefCounter<uv::RunLoop>{new uv::RunLoop{}};

  V8Initializer::SetV8Flag("--expose-gc");
  V8Initializer::SetV8Flag("--trace-gc");

  isolate_handle_ = base::RefCounter<IsolateHandle>(new IsolateHandle{this});
  isolate_ = isolate_handle_->GetIsolate();

  const v8::Local object_template{
      Dao::GetStaticWrapperTypeInfo()->GetV8InstanceTemplate(isolate_)};
  isolate_handle_->SetDefaultContext(object_template);

  console_delegate_ = std::make_unique<QtConsoleDelegate>(this);
  v8::debug::SetConsoleDelegate(isolate_, console_delegate_.get());
}

void RunManager::End() {
  {
    std::lock_guard<std::mutex> lock{agent_mutex_};
    inspector_agent_.reset();
  }
  v8::debug::SetConsoleDelegate(isolate_, nullptr);
  console_delegate_.reset();
  isolate_handle_.reset();

  run_loop_.Reset();
}

void RunManager::RunLoop() {
  Init();

  v8::Locker locker{isolate_};
  v8::HandleScope handle_scope{isolate_};
  v8::Context::Scope context_scope{
      isolate_handle_->GetContextHandle()->GetContext()};

  run_loop_->Run();

  End();
}

base::RefCounter<uv::TaskRunner> RunManager::GetTaskRunner() {
  if (!run_loop_) {
    return {};
  }
  return run_loop_->GetDefaultTaskRunner();
}

base::RefCounter<uv::TaskRunner> RunManager::CreateTaskRunner() {
  if (!run_loop_) {
    return {};
  }
  return run_loop_->CreateTaskRunner();
}

void RunManager::EnableDebug() {
  if (!debug_.load(std::memory_order_acquire)) {
    debug_.store(true, std::memory_order_release);
    GetTaskRunner()->PostTask(
        [this] {
          auto context{isolate_handle_->GetContextHandle()->GetContext()};
          std::lock_guard<std::mutex> lock{agent_mutex_};
          inspector_agent_ = std::make_unique<embd::InspectorAgent>(
              isolate_, context, *run_loop_.Get(), 12345);
        },
        uv::TaskRunner::kHigh);
  }
}

void RunManager::DisableDebug() {
  if (debug_.load(std::memory_order_acquire)) {
    debug_.store(false, std::memory_order_release);
    {
      std::lock_guard<std::mutex> lock{agent_mutex_};
      inspector_agent_->quitMessageLoopOnPause();
    }
    GetTaskRunner()->PostTask(
        [this] {
          {
            std::lock_guard<std::mutex> lock{agent_mutex_};
            inspector_agent_.reset();
          }
          v8::debug::SetConsoleDelegate(isolate_, console_delegate_.get());
        },
        uv::TaskRunner::kHigh);
  }
}

bool RunManager::IsDebuging() {
  return debug_.load(std::memory_order_acquire);
}

void RunManager::TerminateExecution() {
  isolate_->TerminateExecution();
}

base::RefCounter<IsolateHandle> RunManager::GetHandle() const {
  return isolate_handle_.get();
}

QtV8GUI* RunManager::GetUI() const {
  return gui_.GetSafePtr();
}

void RunManager::RunCode(const QString& code) {
  GetTaskRunner()->PostTask(
      [isolate{isolate_}, code{code}] {
        embd::ScriptState* script_state{
            embd::ScriptState::ForCurrentRealm(isolate)};
        embd::ScriptState::Scope script_state_scope{script_state};
        v8::Local<v8::Context> context{script_state->GetContext()};
        v8::TryCatch try_catch{isolate};

        const QByteArray utf8_data{code.toUtf8()};
        const v8::Local source{embd::V8String(isolate, utf8_data.constData())};
        auto script_origin{
            v8::ScriptOrigin{embd::V8String(isolate, "qtv8.js")}};
        v8::Local<v8::Value> result;
        v8::Local<v8::Script> script;
        if (v8::Script::Compile(context, source, &script_origin)
                .ToLocal(&script)) {
          if (script->Run(context).ToLocal(&result)) {
            SPDLOG_INFO("exec code ok.");
            return;
          }
        }
        if (try_catch.HasCaught() && try_catch.CanContinue()) {
          result = try_catch.Exception();
          try_catch.Reset();
          SPDLOG_WARN("exec code exception-> {}",
                      *v8::String::Utf8Value{isolate, result});
        }
      },
      uv::TaskRunner::kNormal);
}

void RunManager::Quit() {
  if (!run_loop_) {
    return;
  }
  DisableDebug();
  run_loop_->Stop();
}

}  // namespace qtv8
