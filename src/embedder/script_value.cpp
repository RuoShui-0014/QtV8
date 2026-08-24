#include "embedder/script_value.h"

#include "embedder/script_state.h"
#include "embedder/v8_traits.h"
#include "v8-exception.h"

namespace embd {

v8::Local<v8::Value> ScriptValue::V8Value() const {
  return IsEmpty() ? v8::Local<v8::Value>() : value_.Get(GetIsolate());
}

v8::Local<v8::Value> ScriptValue::V8ValueFor(ScriptState* script_state) const {
  if (IsEmpty()) {
    return v8::Local<v8::Value>();
  }

  return value_.Get(GetIsolate());
}

bool ScriptValue::ToString(String& result) const {
  if (IsEmpty()) {
    return false;
  }

  v8::Isolate* isolate{GetIsolate()};
  BT_DCHECK(isolate->InContext());
  v8::Local<v8::String> string{
      V8Value()->ToString(isolate->GetCurrentContext()).ToLocalChecked()};
  v8::TryCatch try_catch{isolate};
  ExceptionState exception_state{isolate};
  result =
      NativeValueTraits<String>::NativeValue(isolate, string, exception_state);
  if (try_catch.HasCaught()) {
    try_catch.Reset();
    return false;
  }
  return true;
}

ScriptValue ScriptValue::CreateNull(v8::Isolate* isolate) {
  return ScriptValue{isolate, v8::Null(isolate)};
}

}  // namespace embd
