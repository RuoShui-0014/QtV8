#include "gui/run_manager.h"

#include <qcoreapplication.h>
#include <src/debug/debug-interface.h>
#include <ui_QtV8GUI.h>

#include <QTimer>
#include <atomic>

#include "base/ref_counter.h"
#include "embedder/v8_binding.h"
#include "gui/QtV8GUI.h"
#include "gui/qt_console_delegate.h"
#include "inspector_agent.h"
#include "interface/dao.h"
#include "module/context_handle.h"
#include "module/initializer.h"
#include "module/isolate_handle.h"
#include "run_loop/task_runner.h"
#include "script_state.h"

namespace qtv8 {

ScriptTask::ScriptTask(v8::Isolate* isolate,
                       const v8::Local<v8::Context> context,
                       const QString& source)
    : isolate_{isolate}, context_{isolate, context}, source_{source} {}

ScriptTask::~ScriptTask() = default;

void ScriptTask::Run() {}

RunManager::RunManager(QtV8GUI* gui) : gui_{gui} {}

RunManager::~RunManager() {}

void RunManager::Init() {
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
  inspector_agent_.reset();
  v8::debug::SetConsoleDelegate(isolate_, nullptr);
  console_delegate_.reset();
  isolate_handle_.reset();
}

void RunManager::RunLoop() {
  v8::Locker locker{isolate_};
  v8::HandleScope handle_scope{isolate_};
  v8::Context::Scope context_scope{
      isolate_handle_->GetContextHandle()->GetContext()};

  run_loop_.Run();

  End();
}

base::RefCounter<uv::TaskRunner> RunManager::GetTaskRunner() {
  return run_loop_.GetDefaultTaskRunner();
}

base::RefCounter<uv::TaskRunner> RunManager::CreateTaskRunner() {
  return run_loop_.CreateTaskRunner();
}

void RunManager::EnableDebug() {
  if (!debug_.load(std::memory_order_acquire)) {
    debug_.store(true, std::memory_order_release);
    run_loop_.GetDefaultTaskRunner()->PostTask(
        [this] {
          auto context{isolate_handle_->GetContextHandle()->GetContext()};
          inspector_agent_ = std::make_unique<embd::InspectorAgent>(
              isolate_, context, run_loop_, 12345);
        },
        uv::TaskRunner::kHigh);
  }
}

void RunManager::DisableDebug() {
  if (debug_.load(std::memory_order_acquire)) {
    debug_.store(false, std::memory_order_release);
    run_loop_.GetDefaultTaskRunner()->PostTask(
        [this] {
          inspector_agent_.reset();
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
  auto task{std::make_unique<ScriptTask>(
      isolate_, isolate_handle_->GetContextHandle()->GetContext(), code)};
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
          }
        }
        if (try_catch.HasCaught()) {
          result = try_catch.Exception();
          try_catch.Reset();
        }
      },
      uv::TaskRunner::kNormal);
}

void RunManager::Quit() {
  run_loop_.Stop();
}

}  // namespace qtv8
