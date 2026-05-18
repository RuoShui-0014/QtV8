#include "src/gui/v8_runner.h"

#include <qcoreapplication.h>
#include <src/debug/debug-interface.h>
#include <ui_QtV8GUI.h>

#include <QTimer>
#include <memory>

#include "src/embedder/v8_binding.h"
#include "src/gui/QtV8GUI.h"
#include "src/gui/qt_console_delegate.h"
#include "src/interface/dao.h"
#include "src/module/context_handle.h"
#include "src/module/initializer.h"
#include "src/module/isolate_handle.h"
#include "src/module/qt_task_runner.h"
#include "v8_dao.h"


static uint32_t index = 1;

namespace qtv8 {

ScriptTask::ScriptTask(v8::Isolate* isolate,
                       const v8::Local<v8::Context> context,
                       const QString& source)
    : isolate_{isolate}, context_{isolate, context}, source_{source} {}

ScriptTask::~ScriptTask() = default;

void ScriptTask::Run() {
  v8::HandleScope handle_scope{isolate_};
  const v8::Local context{context_.Get(isolate_)};
  v8::Context::Scope context_scope{context};
  v8::TryCatch try_catch{isolate_};

  const QByteArray utf8_data{source_.toUtf8()};
  const v8::Local source{embedder::V8String(isolate_, utf8_data.constData())};
  auto script_origin{v8::ScriptOrigin{embedder::V8String(
      isolate_,
      (QString("QtV8_") + QString::number(index++) + ".js").toUtf8())}};
  v8::Local<v8::Value> result;
  v8::Local<v8::Script> script;
  if (!v8::Script::Compile(context, source, &script_origin).ToLocal(&script)) {
    if (try_catch.HasCaught()) {
      result = try_catch.Exception();
      try_catch.Reset();
    }
  }

  if (!result.IsEmpty() || !script->Run(context).ToLocal(&result)) {
    if (try_catch.HasCaught()) {
      result = try_catch.Exception();
      try_catch.Reset();
    }
  }
}

V8DebugRunner::V8DebugRunner(v8::Isolate* isolate,
                             InspectorAgent* inspector_agent)
    : isolate_{isolate}, inspector_agent_{inspector_agent} {}
V8DebugRunner::~V8DebugRunner() = default;

void V8DebugRunner::PostTask(const V8TaskPriority priority,
                             std::unique_ptr<v8::Task> task) {
  QCoreApplication::postEvent(
      this, new QtV8MicroTask{isolate_, std::move(task)}, priority);
}

bool V8DebugRunner::event(QEvent* event) {
  if (event->type() ==
      static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kMicro)) {
    static_cast<QtV8MicroTask*>(event)->Run();
    event->accept();
    return true;
  }
  return QObject::event(event);
}

V8Runner::V8Runner(QtV8GUI* gui) : QEventLoop{nullptr}, gui_{gui} {
  connect(this, &V8Runner::SignalClear, gui_.GetSafePtr(), &QtV8GUI::SlotClean,
          Qt::QueuedConnection);
  connect(gui_.GetSafePtr(), &QtV8GUI::SignalRunCode, this,
          &V8Runner::SlotRunCode, Qt::QueuedConnection);
  connect(this, &V8Runner::SignalDebug, this, &V8Runner::SlotDebug,
          Qt::QueuedConnection);
}

V8Runner::~V8Runner() {
  disconnect(this, &V8Runner::SignalClear, gui_.GetSafePtr(),
             &QtV8GUI::SlotClean);
  disconnect(gui_.GetSafePtr(), &QtV8GUI::SignalRunCode, this,
             &V8Runner::SlotRunCode);
}

void V8Runner::Init() {
  V8Initializer::SetV8Flag("--expose-gc");
  V8Initializer::SetV8Flag("--trace-gc");

  isolate_handle_ = std::make_shared<IsolateHandle>(this);
  isolate_ = isolate_handle_->GetIsolate();

  const v8::Local object_template{V8Dao::GetWrapperTypeInfo()
                                      ->GetV8ClassTemplate(isolate_)
                                      .As<v8::FunctionTemplate>()
                                      ->InstanceTemplate()};
  isolate_handle_->SetDefaultContext(object_template);

  console_delegate_ = std::make_unique<QtConsoleDelegate>(this);
  v8::debug::SetConsoleDelegate(isolate_, console_delegate_.get());
}

void V8Runner::End() {
  inspector_agent_.reset();
  v8::debug::SetConsoleDelegate(isolate_, nullptr);
  console_delegate_.reset();
  isolate_handle_.reset();
}

void V8Runner::RunLoop() {
  v8::Locker locker{isolate_};
  v8::HandleScope handle_scope{isolate_};
  v8::Context::Scope context_scope{
      isolate_handle_->GetContextHandle()->GetContext()};

  connect(QAbstractEventDispatcher::instance(),
          &QAbstractEventDispatcher::awake, this,
          [this] { isolate_->PerformMicrotaskCheckpoint(); });
  std::function<void()> loop_step;
  loop_step = [this, &loop_step] { QTimer::singleShot(10, this, loop_step); };
  QTimer::singleShot(10, this, loop_step);
  exec(QEventLoop::EventLoopExec);

  End();
}

void V8Runner::PostTask(const V8TaskPriority priority,
                        std::unique_ptr<v8::Task> task) {
  QCoreApplication::postEvent(
      this, new QtV8MacroTask{isolate_, std::move(task)}, priority);
}

void V8Runner::EnableDebug() {
  emit SignalDebug();
  debug_.store(true, std::memory_order_release);
}

void V8Runner::TerminateExecution() {
  isolate_->TerminateExecution();
}

bool V8Runner::event(QEvent* event) {
  // 处理微任务
  if (event->type() ==
      static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kMicro)) {
    static_cast<QtV8MicroTask*>(event)->Run();
    event->accept();
    return true;
  }
  // 处理宏任务
  if (event->type() ==
      static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kMacro)) {
    static_cast<QtV8MacroTask*>(event)->Run();
    event->accept();
    return true;
  }
  // 处理空闲任务
  if (event->type() ==
      static_cast<QEvent::Type>(QtV8TaskRunner::TaskType::kIdle)) {
    static_cast<QtV8IdleTask*>(event)->Run();
    event->accept();
    return true;
  }
  // 其他任务
  return QObject::event(event);
}

IsolateHandle* V8Runner::GetHandle() const {
  return isolate_handle_.get();
}

QtV8GUI* V8Runner::GetUI() const {
  return gui_.GetSafePtr();
}

void V8Runner::SlotDebug() {
  inspector_agent_ = std::make_unique<InspectorAgent>(this, 10001);
}

void V8Runner::SlotRunCode(const QString& code) {
  auto task{std::make_unique<ScriptTask>(
      isolate_, isolate_handle_->GetContextHandle()->GetContext(), code)};
  PostTask(V8TaskPriority::Macrotask, std::move(task));
}

void V8Runner::SlotQuit() {
  quit();
}

}  // namespace qtv8
