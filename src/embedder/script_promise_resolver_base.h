#pragma once

#include "base/callback.h"
#include "base/config.h"
#include "cppgc/garbage-collected.h"
#include "embedder/persistent.h"
#include "embedder/script_promise.h"
#include "embedder/script_state.h"
#include "embedder/script_wrappable.h"
#include "embedder/v8_traits.h"

namespace embd {

template <typename IDLResolvedType>
class ScriptPromiseResolver;

class BASE_EXPORT ScriptPromiseResolverBase
    : public cppgc::GarbageCollected<ScriptPromiseResolverBase> {
 public:
  ScriptPromiseResolverBase(const ScriptPromiseResolverBase&) = delete;
  ScriptPromiseResolverBase& operator=(const ScriptPromiseResolverBase&) =
      delete;
  virtual ~ScriptPromiseResolverBase();

  // Anything that can be passed to ToV8Traits can be passed to this
  //   function.
  template <typename JSType, typename EmbdType>
  void Reject(EmbdType value) {
    if (!PrepareToResolveOrReject<kRejecting>()) {
      return;
    }
    ResolveOrReject<JSType, EmbdType>(std::move(value));
  }
  void Reject(v8::Local<v8::Value> value);
  void Reject(ScriptWrappable* value);
  void Reject(const char* value);
  void Reject(bool value);
  // void Reject() { Reject<JSUndefined>(ToV8UndefinedGenerator()); }

  // void RejectWithDOMException(DOMExceptionCode exception_code,
  //                             const String& message);
  // void RejectWithSecurityError(const String& sanitized_message,
  //                              const String& unsanitized_message);
  // void RejectWithTypeError(const String& message);
  // void RejectWithRangeError(const String& message);
  // void RejectWithWasmCompileError(const String& message);

  ScriptState* GetScriptState() const { return script_state_.Get(); }

  template <typename IDLResolvedType>
  ScriptPromiseResolver<IDLResolvedType>* DowncastTo() {
    return static_cast<ScriptPromiseResolver<IDLResolvedType>*>(this);
  }

  virtual void Trace(cppgc::Visitor*) const;

 private:
  template <typename IDLResolvedType>
  friend class ScriptPromiseResolver;

  explicit ScriptPromiseResolverBase(ScriptState* script_state);

  enum ResolutionState {
    kPending,
    kResolving,
    kRejecting,
    kDone,
  };

  template <ResolutionState new_state>
  bool PrepareToResolveOrReject() {
    static_assert(new_state == kResolving || new_state == kRejecting);

    if (state_ != kPending) {
      return false;
    }
    state_ = new_state;
    return true;
  }

  template <typename JSType, typename EmbdType>
  void ResolveOrReject(EmbdType value) {
    ScriptState::Scope scope{script_state_.Get()};
    {
      v8::Isolate* isolate{script_state_->GetIsolate()};
      v8::Isolate::AllowJavascriptExecutionScope allow_scope{isolate};
      v8::MicrotasksScope microtasks_scope{
          isolate, script_state_->GetContext()->GetMicrotaskQueue(),
          v8::MicrotasksScope::kDoNotRunMicrotasks};
      value_.Reset(isolate,
                   ToV8Traits<JSType>::ToV8(script_state_, std::move(value)));
    }
    NotifyResolveOrReject();
  }

  void NotifyResolveOrReject();

  v8::TracedReference<v8::Promise::Resolver> resolver_;
  ResolutionState state_;
  cppgc::Member<ScriptState> script_state_;
  v8::TracedReference<v8::Value> value_;
};

template <typename IDLResolvedType>
class ScriptPromiseResolver final : public ScriptPromiseResolverBase {
 public:
  explicit ScriptPromiseResolver(ScriptState* script_state)
      : ScriptPromiseResolverBase(script_state) {}

  template <typename EmbdType>
  void Resolve(EmbdType value) {
    if (!PrepareToResolveOrReject<kResolving>()) {
      return;
    }
    ResolveOrReject<IDLResolvedType, EmbdType>(std::move(value));
  }

  v8::Local<v8::Promise> V8Promise() {
    BT_CHECK(!resolver_.IsEmpty());
    return resolver_.Get(script_state_->GetIsolate())->GetPromise();
  }

  ScriptPromise<IDLResolvedType> Promise() {
    return ScriptPromise<IDLResolvedType>(script_state_->GetIsolate(),
                                          V8Promise());
  }

  template <typename... Args>
  base::Callback<void(Args...)> WrapCallbackInScriptScope(
      base::Callback<void(ScriptPromiseResolver<IDLResolvedType>*, Args...)>
          callback) {
    return base::Callback(
        [](ScriptPromiseResolver<IDLResolvedType>* resolver,
           base::Callback<void(ScriptPromiseResolver<IDLResolvedType>*,
                               Args...)> callback,
           Args... args) {
          ScriptState* script_state{resolver->GetScriptState()};
          if (script_state->GetContext().IsEmpty()) {
            return;
          }
          ScriptState::Scope script_state_scope{script_state};
          callback(resolver, std::move(args)...);
        },
        WrapPersistent(this), std::move(callback));
  }
};

}  // namespace embd
