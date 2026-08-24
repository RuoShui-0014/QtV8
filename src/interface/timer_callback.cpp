#include "interface/timer_callback.h"

#include "v8-object.h"

namespace qtv8 {

TimerCallback::TimerCallback(v8::Local<v8::Object> callback)
    : embd::CallbackFunctionBase{callback} {}

TimerCallback::~TimerCallback() {}

void TimerCallback::RunCall() {
  auto* script_state{CallbackRelevantScriptState()};
  embd::ScriptState::Scope scope{script_state};
  Call(script_state->GetContext()->Global(), args_);
}

void TimerCallback::SetArgs(const std::vector<embd::ScriptValue>& args) {
  args_ = std::move(args);
}

void TimerCallback::Trace(cppgc::Visitor* visitor) const {
  for (const auto& arg : args_) {
    visitor->Trace(arg);
  }
  embd::CallbackFunctionBase::Trace(visitor);
}

}  // namespace qtv8
