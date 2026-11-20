#include "module/initializer.h"

#include <include/libplatform/libplatform.h>
#include <include/v8-cppgc.h>

#include "module/qt_platform.h"

namespace qtv8 {

V8Initializer& V8Initializer::GetInstance() {
  static V8Initializer v8Init{};
  return v8Init;
}

V8Initializer::V8Initializer() {
  platform_ = std::make_unique<QtV8Platform>();
  v8::V8::InitializePlatform(platform_.get());
  // V8 14 起 v8::V8::Initialize() 内部会在 cppgc 未初始化时调用
  // cppgc::InitializeProcess()，这里不能再显式初始化，否则会触发
  // `Check failed: !internal::g_page_allocator.`。
  v8::V8::Initialize();
  inited_ = true;
}

V8Initializer::~V8Initializer() {
  cppgc::ShutdownProcess();
  v8::V8::Dispose();
  v8::V8::DisposePlatform();
}

void V8Initializer::Init() {
  v8::V8::InitializeICUDefaultLocation("");
  v8::V8::InitializeExternalStartupData("");
  platform_ = v8::platform::NewDefaultPlatform(
      2, v8::platform::IdleTaskSupport::kEnabled);
  v8::V8::InitializePlatform(platform_.get());
  // 同上：cppgc 的进程级初始化已由 v8::V8::Initialize() 完成。
  v8::V8::Initialize();

  inited_ = true;
}

void V8Initializer::SetV8Flag(const char* flag) {
  v8::V8::SetFlagsFromString(flag);
}

bool V8Initializer::Inited() const {
  return inited_;
}

v8::Platform* V8Initializer::GetPlatform() const {
  return platform_.get();
}

std::shared_ptr<v8::TaskRunner> V8Initializer::GetTaskRunner(
    v8::Isolate* isolate) const {
  return platform_->GetForegroundTaskRunner(isolate);
}

}  // namespace qtv8
