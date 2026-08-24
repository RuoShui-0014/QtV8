#pragma once

#include "embedder/callback_function_base.h"
#include "embedder/script_value.h"

namespace qtv8 {

class TimerCallback : public embd::CallbackFunctionBase {
 public:
  TimerCallback(v8::Local<v8::Object> callback);
  ~TimerCallback();

  void RunCall();

  void SetArgs(const std::vector<embd::ScriptValue>& args);

  void Trace(cppgc::Visitor* visitor) const override;

 private:
  std::vector<embd::ScriptValue> args_;
};

}  // namespace qtv8
