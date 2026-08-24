#pragma once

#include "embedder/script_state.h"

namespace embd {

template <typename IDLResolvedType>
class ScriptPromise {
  //   STACK_ALLOCATED();

 public:
  ScriptPromise() = default;

  static ScriptPromise<IDLResolvedType> FromV8Promise(
      v8::Isolate* isolate,
      v8::Local<v8::Promise> promise) {
    return ScriptPromise<IDLResolvedType>(isolate, promise);
  }

  static ScriptPromise<IDLResolvedType> FromV8Value(
      ScriptState* script_state,
      v8::Local<v8::Value> value) {
    if (value.IsEmpty()) {
      return ScriptPromise<IDLResolvedType>();
    }

    v8::Isolate* isolate{script_state->GetIsolate()};
    if (value->IsPromise()) {
      return ScriptPromise<IDLResolvedType>{isolate, value.As<v8::Promise>()};
    }

    v8::Local<v8::Context> context{script_state->GetContext()};
    v8::MicrotasksScope microtasks_scope(
        isolate, script_state->GetContext()->GetMicrotaskQueue(),
        v8::MicrotasksScope::kDoNotRunMicrotasks);
    auto resolver{v8::Promise::Resolver::New(context).ToLocalChecked()};
    std::ignore = resolver->Resolve(context, value);
    return ScriptPromise<IDLResolvedType>{isolate, resolver->GetPromise()};
  }

  static ScriptPromise<IDLResolvedType> Reject(ScriptState* script_state,
                                               v8::Local<v8::Value> value) {
    if (value.IsEmpty()) {
      return ScriptPromise<IDLResolvedType>();
    }
    v8::Isolate* isolate{script_state->GetIsolate()};
    v8::Local<v8::Context> context{script_state->GetContext()};
    v8::MicrotasksScope microtasks_scope(
        isolate, script_state->GetContext()->GetMicrotaskQueue(),
        v8::MicrotasksScope::kDoNotRunMicrotasks);
    auto resolver{v8::Promise::Resolver::New(context).ToLocalChecked()};
    std::ignore = resolver->Reject(context, value);
    return ScriptPromise<IDLResolvedType>{isolate, resolver->GetPromise()};
  }

  v8::Local<v8::Promise> V8Promise() const { return promise_.Get(isolate_); }
  bool IsEmpty() const { return promise_.IsEmpty(); }

  // Marks this promise as handled to avoid reporting unhandled rejections.
  void MarkAsHandled() {
    if (!IsEmpty()) {
      V8Promise()->MarkAsHandled();
    }
  }

  void MarkAsSilent() {
    if (!IsEmpty()) {
      V8Promise()->MarkAsSilent();
    }
  }

  bool operator==(const ScriptPromise<IDLResolvedType>& value) const {
    return promise_ == value.promise_;
  }

  bool operator!=(const ScriptPromise<IDLResolvedType>& value) const {
    return !operator==(value);
  }

 private:
  template <typename IDLType>
  friend class ScriptPromiseResolver;

  ScriptPromise(v8::Isolate* isolate, v8::Local<v8::Promise> promise)
      : isolate_{isolate}, promise_{isolate, promise} {}

  v8::Isolate* isolate_;
  v8::TracedReference<v8::Promise> promise_;
};

class EmptyPromise {
  //   STACK_ALLOCATED();

 public:
  template <typename IDLType>
  // Intentionally permit implicit conversion. NOLINTNEXTLINE.
  operator ScriptPromise<IDLType>() {
    return ScriptPromise<IDLType>();
  }
};

}  // namespace embd
