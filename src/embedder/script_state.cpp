#include "embedder/script_state.h"

#include "embedder/script_wrappable.h"

namespace embd {

// static
ScriptState* ScriptState::Create(v8::Local<v8::Context> context) {
  return embd::MakeCppgcObject<ScriptState>(context->GetIsolate(), context);
}

ScriptState::ScriptState(v8::Local<v8::Context> context)
    : isolate_(context->GetIsolate()),
      context_(isolate_, context),
      per_context_data_(
          embd::MakeCppgcObject<embd::V8PerContextData>(isolate_, context)) {
  context_.SetWeak(this, &OnV8ContextCollectedCallback,
                   v8::WeakCallbackType::kParameter);
  context->SetAlignedPointerInEmbedderData(kV8ContextPerContextDataIndex, this);
}

ScriptState::~ScriptState() {
  BT_DCHECK(!per_context_data_);
  BT_DCHECK(context_.IsEmpty());
}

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

  // Cut the reference from ScriptState to V8 context.
  context_.Clear();
}

void ScriptState::OnV8ContextCollectedCallback(
    const v8::WeakCallbackInfo<ScriptState>& data) {
  data.GetParameter()->context_.Clear();
}
}  // namespace embd
