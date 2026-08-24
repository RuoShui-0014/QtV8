#pragma once

#include <v8.h>

#include "base/check.h"
#include "base/config.h"
#include "cppgc/persistent.h"
#include "embedder/v8_per_context_data.h"
#include "embedder/version_macros.h"
#include "embedder/wrapper_type_info.h"
#include "v8-cppgc.h"
#include "v8-persistent-handle.h"

namespace embd {

class BASE_EXPORT ScriptState : public cppgc::GarbageCollected<ScriptState> {
 public:
  class Scope final {
   public:
    explicit Scope(ScriptState* script_state)
        : handle_scope_{script_state->GetIsolate()},
          context_{script_state->GetContext()} {
      BT_DCHECK(script_state->ContextIsValid());
      context_->Enter();
    }

    ~Scope() { context_->Exit(); }

   private:
    v8::HandleScope handle_scope_;
    v8::Local<v8::Context> context_;
  };

  class EscapableScope final {
   public:
    explicit EscapableScope(ScriptState* script_state)
        : handle_scope_{script_state->GetIsolate()},
          context_{script_state->GetContext()} {
      BT_DCHECK(script_state->ContextIsValid());
      context_->Enter();
    }

    ~EscapableScope() { context_->Exit(); }

    v8::Local<v8::Value> Escape(v8::Local<v8::Value> value) {
      return handle_scope_.Escape(value);
    }

   private:
    v8::EscapableHandleScope handle_scope_;
    v8::Local<v8::Context> context_;
  };

  static ScriptState* Create(v8::Local<v8::Context>);

  ScriptState(const ScriptState&) = delete;
  ScriptState& operator=(const ScriptState&) = delete;
  virtual ~ScriptState();

  virtual void Trace(cppgc::Visitor*) const;

  static ScriptState* ForCurrentRealm(v8::Isolate* isolate) {
    BT_DCHECK(isolate->InContext());
    return From(isolate, isolate->GetCurrentContext());
  }

  static ScriptState* ForCurrentRealm(
      const v8::FunctionCallbackInfo<v8::Value>& info) {
    return ForCurrentRealm(info.GetIsolate());
  }

  static ScriptState* ForCurrentRealm(
      const v8::PropertyCallbackInfo<v8::Value>& info) {
    return ForCurrentRealm(info.GetIsolate());
  }

  static ScriptState* ForRelevantRealm(v8::Isolate* isolate,
                                       v8::Local<v8::Object> object) {
    BT_DCHECK(!object.IsEmpty());
    ScriptState* script_state{static_cast<ScriptState*>(
        object->GetAlignedPointerFromEmbedderDataInCreationContext(
#if V8_AT_LEAST(13, 0, 0)
            isolate,
#endif
            kV8ContextPerContextDataIndex))};
    BT_DCHECK(script_state);
    return script_state;
  }

  static ScriptState* From(v8::Isolate* isolate,
                           v8::Local<v8::Context> context) {
    BT_DCHECK(!context.IsEmpty());
    ScriptState* script_state{
        static_cast<ScriptState*>(context->GetAlignedPointerFromEmbedderData(
#if V8_AT_LEAST(13, 0, 0)
            isolate,
#endif
            kV8ContextPerContextDataIndex))};
    BT_DCHECK(script_state);
    BT_DCHECK(script_state->context_ == context);
    return script_state;
  }

  static ScriptState* MaybeFrom(v8::Isolate* isolate,
                                v8::Local<v8::Context> context) {
    BT_DCHECK(!context.IsEmpty());
    if (context->GetNumberOfEmbedderDataFields() <=
        kV8ContextPerContextDataIndex) {
      return nullptr;
    }
    ScriptState* script_state{
        static_cast<ScriptState*>(context->GetAlignedPointerFromEmbedderData(
#if V8_AT_LEAST(13, 0, 0)
            isolate,
#endif
            kV8ContextPerContextDataIndex))};
    BT_DCHECK(!script_state || script_state->context_ == context);
    return script_state;
  }

  v8::Isolate* GetIsolate() const { return isolate_; }

  v8::Local<v8::Context> GetContext() const { return context_.Get(isolate_); }
  bool ContextIsValid() const {
    return !context_.IsEmpty() && per_context_data_;
  }
  void DetachGlobalObject();

  V8PerContextData* PerContextData() const { return per_context_data_.Get(); }
  void DisposePerContextData();

  // This method is expected to be called only from
  // WorkerOrWorkletScriptController to run operations that should have been
  // invoked by a weak callback if a V8 GC were run, in a worker thread
  // termination.
  void DissociateContext();

  //  protected:
  ScriptState(v8::Local<v8::Context> context);

 private:
  static void OnV8ContextCollectedCallback(
      const v8::WeakCallbackInfo<ScriptState>&);

  v8::Isolate* isolate_;
  // This persistent handle is weak.
  v8::Persistent<v8::Context> context_;
  cppgc::Member<V8PerContextData> per_context_data_;

  static constexpr int kV8ContextPerContextDataIndex =
      static_cast<int>(embd::kScriptStateDataStartIndex);
  cppgc::Persistent<ScriptState> reference_from_v8_context_{this};
};

}  // namespace embd
