#include "embedder/script_state.h"

#include "embedder/script_wrappable.h"
#include "spdlog/spdlog.h"

namespace embd {

// static
ScriptState* ScriptState::Create(v8::Local<v8::Context> context) {
  return embd::MakeIsolateCppgcObject<ScriptState>(context->GetIsolate(),
                                                   context);
}

ScriptState::ScriptState(v8::Local<v8::Context> context)
    : isolate_{context->GetIsolate()},
      context_{isolate_, context},
      per_context_data_{
          embd::MakeIsolateCppgcObject<embd::V8PerContextData>(isolate_,
                                                               context)} {
  context_.SetWeak(this, &OnV8ContextCollectedCallback,
                   v8::WeakCallbackType::kParameter);
  context->SetAlignedPointerInEmbedderData(kV8ContextPerContextDataIndex, this);
}

ScriptState::~ScriptState() {}

void ScriptState::Trace(cppgc::Visitor* visitor) const {
  visitor->Trace(per_context_data_);
}

void ScriptState::DetachGlobalObject() {
  BT_DCHECK(!context_.IsEmpty());
  GetContext()->DetachGlobal();
}

void ScriptState::DisposePerContextData() {
  v8::HandleScope scope(GetIsolate());
  per_context_data_->Dispose();
  per_context_data_ = nullptr;
}

void ScriptState::DissociateContext() {
  BT_DCHECK(!per_context_data_);

  // On a worker thread we tear down V8's isolate without running a GC.
  // Alternately we manually clear all references between V8 and Blink, and run
  // operations that should have been invoked by weak callbacks if a GC were
  // run.

  v8::HandleScope scope(GetIsolate());
  // Cut the reference from V8 context to ScriptState.
  GetContext()->SetAlignedPointerInEmbedderData(kV8ContextPerContextDataIndex,
                                                nullptr);
  reference_from_v8_context_.Clear();

  // Cut the reference from ScriptState to V8 context.
  context_.Reset();
}

void ScriptState::OnV8ContextCollectedCallback(
    const v8::WeakCallbackInfo<ScriptState>& data) {
  SPDLOG_TRACE("v8 context ScriptState release.");
  data.GetParameter()->reference_from_v8_context_.Clear();
  data.GetParameter()->context_.Reset();
}

}  // namespace embd
