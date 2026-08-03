#pragma once

#include <v8.h>

#include "embedder/script_wrappable.h"
#include "embedder/v8_per_isolate_data.h"
#include "embedder/wrapper_type_info.h"

namespace embd {

template <class V8T, class T>
class V8InterfaceBridge {
 public:
  static T* ToWrappable(v8::Isolate* isolate, v8::Local<v8::Value> value) {
    return HasInstance(isolate, value)
               ? ToWrappableUnsafe(isolate, value.As<v8::Object>())
               : nullptr;
  }

  static T* ToWrappableUnsafe(v8::Isolate* isolate,
                              v8::Local<v8::Object> value) {
    return static_cast<T*>(
        v8::Object::Unwrap<ScriptWrappable>(isolate, value, V8T::kTagRange));
  }

  static bool HasInstance(v8::Isolate* isolate, v8::Local<v8::Value> value) {
    return V8PerIsolateData::From(isolate)->HasInstance(
        V8T::GetWrapperTypeInfo(), value);
  }

  // Migration adapter
  static bool HasInstance(v8::Local<v8::Value> value, v8::Isolate* isolate) {
    return HasInstance(isolate, value);
  }

  static T* ToImpl(v8::Local<v8::Object> value) {
    return ToWrappableUnsafe(value);
  }

  static T* ToImplWithTypeCheck(v8::Isolate* isolate,
                                v8::Local<v8::Value> value) {
    return ToWrappable(isolate, value);
  }
};

}  // namespace embd
