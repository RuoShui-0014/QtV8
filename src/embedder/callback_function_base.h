#pragma once

#include "base/config.h"
#include "cppgc/garbage-collected.h"
#include "embedder/script_state.h"
#include "v8-cppgc.h"
#include "v8-isolate.h"
#include "v8-traced-handle.h"
#include "v8.h"  // IWYU pragma: keep

namespace embd {

class ScriptValue;

class BASE_EXPORT CallbackFunctionBase
    : public cppgc::GarbageCollected<CallbackFunctionBase> {
 public:
  virtual ~CallbackFunctionBase();

  virtual void Trace(cppgc::Visitor* visitor) const;

  v8::Local<v8::Object> CallbackObject() {
    return callback_function_.Get(GetIsolate());
  }
  v8::Local<v8::Object> ToV8([[maybe_unused]] v8::Isolate*) {
    return callback_function_.Get(GetIsolate());
  }

  bool CanCallable() { return CallbackObject()->IsCallable(); }

  v8::Isolate* GetIsolate() const {
    return incumbent_script_state_->GetIsolate();
  }

  virtual v8::Local<v8::Value> Call(v8::Local<v8::Value> recv,
                                    std::vector<v8::Local<v8::Value>>& args);

  virtual v8::Local<v8::Value> Call(v8::Local<v8::Value> recv,
                                    const std::vector<embd::ScriptValue>& args);

  ScriptState* CallbackRelevantScriptState() const {
    return callback_relevant_script_state_;
  }

  ScriptState* IncumbentScriptState() const { return incumbent_script_state_; }

  bool IsConstructor() const { return CallbackFunction()->IsConstructor(); }

  void DisposeV8FunctionImmediatelyToReduceMemoryFootprint() {
    callback_function_.Reset();
  }

 protected:
  explicit CallbackFunctionBase(v8::Local<v8::Object>);

  v8::Local<v8::Function> CallbackFunction() const {
    return callback_function_.Get(GetIsolate()).As<v8::Function>();
  }

 private:
  v8::TracedReference<v8::Object> callback_function_;
  cppgc::Member<embd::ScriptState> incumbent_script_state_;
  cppgc::Member<embd::ScriptState> callback_relevant_script_state_;
};

}  // namespace embd
