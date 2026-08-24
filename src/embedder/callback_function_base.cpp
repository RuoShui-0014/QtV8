#include "embedder/callback_function_base.h"

#include <vector>

#include "embedder/script_value.h"
#include "v8-local-handle.h"

namespace embd {

CallbackFunctionBase::CallbackFunctionBase(
    v8::Local<v8::Object> callback_function) {
  v8::Isolate* isolate{callback_function->GetIsolate()};
  callback_function_.Reset(isolate, callback_function);

  incumbent_script_state_ =
      ScriptState::From(isolate, isolate->GetIncumbentContext());

  if (callback_function->IsFunction()) {
    callback_relevant_script_state_ =
        ScriptState::ForRelevantRealm(isolate, callback_function);
  } else {
    v8::MaybeLocal<v8::Context> creation_context =
        callback_function->GetCreationContext();
    callback_relevant_script_state_ =
        ScriptState::From(isolate, creation_context.ToLocalChecked());
  }
}
CallbackFunctionBase::~CallbackFunctionBase() {}

v8::Local<v8::Value> CallbackFunctionBase::Call(
    v8::Local<v8::Value> recv,
    std::vector<v8::Local<v8::Value>>& args) {
  ScriptState::Scope callback_relevant_context_scope(
      callback_relevant_script_state_);
  v8::Local<v8::Context> context{IncumbentScriptState()->GetContext()};
  v8::Context::BackupIncumbentScope backup_incumbent_scope(context);
  v8::Local<v8::Value> result;
  auto maybe_value{
      callback_function_.Get(GetIsolate())
          ->CallAsFunction(context, recv, args.size(), args.data())};
  if (maybe_value.ToLocal(&result)) {
    return result;
  }
  return result;
}

v8::Local<v8::Value> CallbackFunctionBase::Call(
    v8::Local<v8::Value> recv,
    const std::vector<embd::ScriptValue>& args) {
  ScriptState::Scope callback_relevant_context_scope(
      callback_relevant_script_state_);
  v8::Local<v8::Context> context{IncumbentScriptState()->GetContext()};
  v8::Context::BackupIncumbentScope backup_incumbent_scope(context);
  v8::Local<v8::Value> result;
  std::vector<v8::Local<v8::Value>> args_;
  args_.reserve(args.size());
  for (int i{0}; i < args.size(); i++) {
    args_.push_back(args[i].V8Value());
  }
  auto maybe_value{
      callback_function_.Get(GetIsolate())
          ->CallAsFunction(context, recv, args_.size(), args_.data())};
  if (maybe_value.ToLocal(&result)) {
    return result;
  }
  return result;
}

void CallbackFunctionBase::Trace(cppgc::Visitor* visitor) const {
  visitor->Trace(callback_function_);
  visitor->Trace(callback_relevant_script_state_);
  visitor->Trace(incumbent_script_state_);
}

}  // namespace embd
