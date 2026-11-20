#include "module/context_handle.h"

#include <src/debug/debug-interface.h>

#include "interface/dao.h"
#include "module/isolate_handle.h"
#include "v8_embedded/script_wrappable.h"
#include "v8_embedded/v8_binding.h"

namespace qtv8 {

ContextHandle::ContextHandle(
    const base::RefCounter<IsolateHandle>& isolate_handle)
    : isolate_{isolate_handle->GetIsolate()}, isolate_handle_{isolate_handle} {}

ContextHandle::~ContextHandle() = default;

v8::Local<v8::Value> ContextHandle::RunCode(const char* code) {
  v8::Isolate* isolate{GetIsolate()};
  v8::HandleScope handle_scope{isolate};
  const v8::Local context{default_context_.Get(isolate)};
  v8::Context::Scope context_scope{context};
  v8::TryCatch try_catch{isolate};

  v8::Local<v8::Script> script;
  v8::Local<v8::Value> result;
  const v8::Local source{embd::V8String(isolate, code)};
  if (!v8::Script::Compile(context, source, nullptr).ToLocal(&script)) {
    if (try_catch.HasCaught()) {
      result = try_catch.Exception();
      try_catch.Reset();
    }
  }

  v8::MaybeLocal<v8::Value> maybe_result{script->Run(context)};
  if (maybe_result.ToLocal(&result)) {
    return result;
  }
  if (try_catch.HasCaught()) {
    result = try_catch.Exception();
    try_catch.Reset();
  }
  return result;
}

v8::Isolate* ContextHandle::GetIsolate() const {
  return isolate_;
}

v8::Local<v8::Context> ContextHandle::GetContext() const {
  return default_context_.Get(isolate_);
}

void ContextHandle::SetContext(
    const v8::Local<v8::ObjectTemplate> global_template) {
  v8::Local context{v8::Context::New(isolate_, nullptr, global_template, {})};
  v8::Context::Scope context_scope{context};
  script_state_ = embd::ScriptState::Create(isolate_, context);
  default_context_ = embd::ScopeHandle{isolate_, context};
  Dao* window{embd::MakeThreadCppgcObject<Dao>()};
  window->AssociateWithWrapper(isolate_, context->Global());
}

void ContextHandle::Release() const {
  default_context_.Get(isolate_).Clear();
}

}  // namespace qtv8
