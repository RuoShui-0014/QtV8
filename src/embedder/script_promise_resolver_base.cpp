#include "embedder/script_promise_resolver_base.h"

#include "embedder/script_wrappable.h"

namespace embd {

ScriptPromiseResolverBase::ScriptPromiseResolverBase(ScriptState* script_state)
    : script_state_(script_state), state_(kPending) {
  auto* isolate{script_state->GetIsolate()};
  v8::HandleScope handle_scope(isolate);
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Context::Scope context_scope(context);
  auto resolver{v8::Promise::Resolver::New(context).ToLocalChecked()};
  resolver_.Reset(isolate, resolver);
}

ScriptPromiseResolverBase::~ScriptPromiseResolverBase() {}

void ScriptPromiseResolverBase::Reject(v8::Local<v8::Value> value) {
  Reject<JSAny>(value);
}

void ScriptPromiseResolverBase::Reject(ScriptWrappable* value) {
  Reject<JSObject>(value);
}

void ScriptPromiseResolverBase::Reject(const char* value) {
  Reject<JSString>(value);
}

void ScriptPromiseResolverBase::Reject(bool value) {
  Reject<JSBoolean>(value);
}

// void ScriptPromiseResolverBase::RejectWithDOMException(
//     DOMExceptionCode exception_code,
//     const String& message) {
//   ScriptState::Scope scope(script_state_.Get());
//   v8::Isolate* isolate = script_state_->GetIsolate();
//   auto exception =
//       V8ThrowDOMException::CreateOrDie(isolate, exception_code, message);
//   ApplyContextToException(script_state_, exception, exception_context_);
//   Reject(exception);
// }

// void ScriptPromiseResolverBase::RejectWithSecurityError(
//     const String& sanitized_message,
//     const String& unsanitized_message) {
//   ScriptState::Scope scope(script_state_.Get());
//   v8::Isolate* isolate = script_state_->GetIsolate();
//   auto exception = V8ThrowDOMException::CreateOrDie(
//       isolate, DOMExceptionCode::kSecurityError, sanitized_message,
//       unsanitized_message);
//   ApplyContextToException(script_state_, exception, exception_context_);
//   Reject(exception);
// }

// String AddContext(const ExceptionContext& context, const String& message) {
//   return ExceptionMessages::AddContextToMessage(
//       context.GetType(), context.GetClassName(), context.GetPropertyName(),
//       message);
// }

// void ScriptPromiseResolverBase::RejectWithTypeError(const String& message) {
//   ScriptState::Scope scope(script_state_.Get());
//   Reject(V8ThrowException::CreateTypeError(
//       script_state_->GetIsolate(), AddContext(exception_context_, message)));
// }

// void ScriptPromiseResolverBase::RejectWithRangeError(const String& message) {
//   ScriptState::Scope scope(script_state_.Get());
//   Reject(V8ThrowException::CreateRangeError(
//       script_state_->GetIsolate(), AddContext(exception_context_, message)));
// }

// void ScriptPromiseResolverBase::RejectWithWasmCompileError(
//     const String& message) {
//   ScriptState::Scope scope(script_state_.Get());
//   Reject(V8ThrowException::CreateWasmCompileError(
//       script_state_->GetIsolate(), AddContext(exception_context_, message)));
// }

void ScriptPromiseResolverBase::NotifyResolveOrReject() {
  ScriptState::Scope scope(script_state_.Get());
  auto* isolate{script_state_->GetIsolate()};
  v8::Isolate::AllowJavascriptExecutionScope allow_scope(isolate);
  v8::MicrotasksScope microtasks_scope(
      isolate, script_state_->GetContext()->GetMicrotaskQueue(),
      v8::MicrotasksScope::kDoNotRunMicrotasks);

  auto resolver{resolver_.Get(isolate)};
  auto value{value_.Get(isolate)};
  if (state_ == kResolving) {
    std::ignore = resolver->Resolve(script_state_->GetContext(), value);
  } else if (state_ == kRejecting) {
    std::ignore = resolver->Reject(script_state_->GetContext(), value);
  }
  state_ = kDone;
  value_.Reset();
}

void ScriptPromiseResolverBase::Trace(cppgc::Visitor* visitor) const {
  visitor->Trace(script_state_);
  visitor->Trace(resolver_);
  visitor->Trace(value_);
}

}  // namespace embd
