#include "src/gui/qt_console_delegate.h"

#include "src/gui/QtV8GUI.h"
#include "src/gui/v8_runner.h"
#include "src/module/isolate_handle.h"

namespace qtv8 {

QtConsoleDelegate::QtConsoleDelegate(V8Runner* runner)
    : runner_{runner}, isolate_{runner_->GetHandle()->GetIsolate()} {}
QtConsoleDelegate::~QtConsoleDelegate() = default;

void QtConsoleDelegate::Assert(const v8::debug::ConsoleCallArguments& args,
                               const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::Log(const v8::debug::ConsoleCallArguments& args,
                            const v8::debug::ConsoleContext&) {
  QString log{"> "};
  bool isFirst{true};
  const v8::Local context{isolate_->GetCurrentContext()};
  for (int i{0}; i < args.Length(); i++) {
    v8::HandleScope handle_scope{isolate_};
    v8::Local arg{args[i]};

    if (arg->IsSymbol()) {
      arg = v8::Local<v8::Symbol>::Cast(arg)->Description(isolate_);
    }

    v8::Local<v8::String> string;
    if (!arg->ToString(context).ToLocal(&string)) {
      return;
    }
    v8::String::Utf8Value str{isolate_, string};
    if (isFirst) {
      isFirst = false;
    } else {
      log.append(" ");
    }
    log.append(*str);
  }
  runner_->GetUI()->AddLog(log);
}
void QtConsoleDelegate::Clear(const v8::debug::ConsoleCallArguments& args,
                              const v8::debug::ConsoleContext& context) {
  runner_->SignalClear();
}

void QtConsoleDelegate::Error(const v8::debug::ConsoleCallArguments& args,
                              const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::Warn(const v8::debug::ConsoleCallArguments& args,
                             const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::Info(const v8::debug::ConsoleCallArguments& args,
                             const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::Debug(const v8::debug::ConsoleCallArguments& args,
                              const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::Profile(const v8::debug::ConsoleCallArguments& args,
                                const v8::debug::ConsoleContext& context) {}

void QtConsoleDelegate::ProfileEnd(const v8::debug::ConsoleCallArguments& args,
                                   const v8::debug::ConsoleContext& context) {}

void QtConsoleDelegate::Time(const v8::debug::ConsoleCallArguments& args,
                             const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::TimeLog(const v8::debug::ConsoleCallArguments& args,
                                const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::TimeEnd(const v8::debug::ConsoleCallArguments& args,
                                const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::TimeStamp(const v8::debug::ConsoleCallArguments& args,
                                  const v8::debug::ConsoleContext&) {}

void QtConsoleDelegate::Trace(const v8::debug::ConsoleCallArguments& args,
                              const v8::debug::ConsoleContext&) {}

}  // namespace qtv8
