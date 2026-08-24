#pragma once

#include <cstdint>
#include <type_traits>
#include <vector>

#include "embedder/check_argument.h"
#include "embedder/emb_string.h"
#include "embedder/exception_state.h"
#include "embedder/js_type.h"
#include "embedder/script_state.h"
#include "embedder/script_value.h"
#include "embedder/script_wrappable.h"
#include "embedder/v8_binding.h"
#include "v8-container.h"
#include "v8-local-handle.h"
#include "v8-object.h"
#include "v8-primitive.h"

namespace embd {

class CallbackFunctionBase;
class DictionaryBase;
class ScriptState;
class ScriptWrappable;

template <typename T, typename SFINAEHelper = void>
struct ToV8Traits;

template <>
struct ToV8Traits<JSUndefined> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 JSUndefined) {
    return v8::Undefined(script_state->GetIsolate());
  }
};

template <>
struct ToV8Traits<JSNull> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state) {
    return v8::Null(script_state->GetIsolate());
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 std::nullptr_t) {
    return v8::Null(script_state->GetIsolate());
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<std::nullptr_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 std::nullptr_t) {
    return v8::Null(script_state->GetIsolate());
  }
};

template <>
struct ToV8Traits<JSBoolean> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 bool value) {
    return v8::Boolean::New(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<bool, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 bool value) {
    return v8::Boolean::New(script_state->GetIsolate(), value);
  }
};

template <>
struct ToV8Traits<JSString> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 const embd::String& value) {
    return embd::V8String(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 const char* value) {
    return embd::V8String(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<embd::String, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 const embd::String& value) {
    return embd::V8String(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<char*, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 const char* value) {
    return embd::V8String(script_state->GetIsolate(), value);
  }
};

template <>
struct ToV8Traits<JSNumber> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 double value) {
    return v8::Number::New(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 int16_t value) {
    return v8::Integer::New(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 uint16_t value) {
    return v8::Integer::NewFromUnsigned(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 int32_t value) {
    return v8::Integer::New(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 uint32_t value) {
    return v8::Integer::NewFromUnsigned(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 int64_t value) {
    return v8::Integer::New(script_state->GetIsolate(), value);
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 uint64_t value) {
    return v8::Integer::NewFromUnsigned(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<double, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 double value) {
    return v8::Number::New(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<int16_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 int16_t value) {
    return v8::Integer::New(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<uint16_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 uint16_t value) {
    return v8::Integer::NewFromUnsigned(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<int32_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 int32_t value) {
    return v8::Integer::New(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<uint32_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 uint32_t value) {
    return v8::Integer::NewFromUnsigned(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<int64_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 int64_t value) {
    return v8::Integer::New(script_state->GetIsolate(), value);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_same<uint64_t, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 uint64_t value) {
    return v8::Integer::NewFromUnsigned(script_state->GetIsolate(), value);
  }
};

template <>
struct ToV8Traits<JSObject> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const v8::Local<v8::Value>& value) {
    BT_DCHECK(!value.IsEmpty());
    return value;
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 ScriptWrappable* value) {
    if (value) {
      return value->ToV8(script_state->GetIsolate());
    }
    return v8::Null(script_state->GetIsolate());
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 CallbackFunctionBase* value) {
    if (value) {
      return value->CallbackObject();
    }
    return v8::Null(script_state->GetIsolate());
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 DictionaryBase* value) {
    if (value) {
      return value->ToV8(script_state);
    }
    return v8::Null(script_state->GetIsolate());
  }
};
template <typename T>
struct ToV8Traits<
    T,
    std::enable_if_t<std::is_base_of<ScriptWrappable, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 ScriptWrappable* value) {
    if (value) {
      return value->ToV8(script_state->GetIsolate());
    }
    return v8::Null(script_state->GetIsolate());
  }
};
template <typename T>
struct ToV8Traits<T,
                  std::enable_if_t<std::is_base_of<DictionaryBase, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 DictionaryBase* value) {
    if (value) {
      return value->ToV8(script_state);
    }
    return v8::Null(script_state->GetIsolate());
  }
};

template <>
struct ToV8Traits<JSFunction> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const v8::Local<v8::Value>& value) {
    BT_DCHECK(!value.IsEmpty());
    return value;
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 CallbackFunctionBase* value) {
    if (value) {
      return value->CallbackObject();
    }
    return v8::Null(script_state->GetIsolate());
  }
};
template <typename T>
struct ToV8Traits<
    T,
    std::enable_if_t<std::is_base_of<CallbackFunctionBase, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(ScriptState* script_state,
                                                 CallbackFunctionBase* value) {
    if (value) {
      return value->CallbackObject();
    }
    return v8::Null(script_state->GetIsolate());
  }
};

template <typename T>
struct ToV8Traits<JSArray<T>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const v8::Local<v8::Value>& value) {
    BT_DCHECK(!value.IsEmpty());
    return value;
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const std::vector<T>& sequence) {
    v8::Isolate* isolate{script_state->GetIsolate()};
    auto current_it{sequence.begin()};
    const auto end_it{sequence.end()};
    const auto callback = [&current_it, end_it, script_state]() {
      std::ignore = end_it;
      auto it = current_it++;
      return ToV8Traits<std::remove_pointer_t<T>>::ToV8(script_state, *it);
    };
    return v8::Array::New(script_state->GetContext(), sequence.size(), callback)
        .ToLocalChecked()
        .template As<v8::Value>();
  }
};
template <typename T>
struct ToV8Traits<std::vector<T>> {
  using RawType = std::remove_pointer_t<T>;

  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const std::vector<T>& sequence) {
    v8::Isolate* isolate{script_state->GetIsolate()};
    auto current_it{sequence.begin()};
    const auto end_it{sequence.end()};
    const auto callback = [&current_it, end_it,
                           script_state]() -> v8::Local<v8::Value> {
      auto it = current_it++;
      return ToV8Traits<RawType>::ToV8(script_state, *it);
    };
    return v8::Array::New(script_state->GetContext(), sequence.size(), callback)
        .ToLocalChecked();
  }
};

template <>
struct ToV8Traits<JSAny> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const v8::Local<v8::Value>& value) {
    BT_DCHECK(!value.IsEmpty());
    return value;
  }
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const ScriptValue& script_value) {
    BT_DCHECK(!script_value.IsEmpty());
    return script_value.V8ValueFor(script_state);
  }
};
template <typename T>
struct ToV8Traits<T, std::enable_if_t<std::is_base_of<ScriptValue, T>::value>> {
  [[nodiscard]] static v8::Local<v8::Value> ToV8(
      ScriptState* script_state,
      const ScriptValue& script_value) {
    BT_DCHECK(!script_value.IsEmpty());
    return script_value.V8ValueFor(script_state);
  }
};

template <typename T>
struct ImplTypeFor {
  using type = T;
};

template <typename T>
struct NativeValueTraits;

template <typename T>
struct NativeValueTraitsBase {
  template <typename... ExtraArgs>
  static decltype(auto) ArgumentValue(v8::Isolate* isolate,
                                      int argument_index,
                                      v8::Local<v8::Value> value,
                                      ExceptionState& exception_state,
                                      ExtraArgs... extra_args) {
    return NativeValueTraits<std::remove_pointer_t<T>>::NativeValue(
        isolate, value, exception_state,
        std::forward<ExtraArgs>(extra_args)...);
  }
};

// undefined
template <>
struct NativeValueTraits<JSUndefined>
    : public NativeValueTraitsBase<JSUndefined> {
  static JSUndefined NativeValue(v8::Isolate* isolate,
                                 v8::Local<v8::Value> value,
                                 ExceptionState& exception_state) {
    if (!ArgItem<JSUndefined>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not undefined.");
      return {};
    }
    return {};
  }
};

// null
template <>
struct NativeValueTraits<JSNull> : NativeValueTraitsBase<JSNull> {
  static std::nullptr_t NativeValue(v8::Isolate* isolate,
                                    v8::Local<v8::Value> value,
                                    ExceptionState& exception_state) {
    if (!ArgItem<JSNull>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not null.");
      return {};
    }
    return {};
  }
};

// boolean
template <>
struct NativeValueTraits<JSBoolean> : NativeValueTraitsBase<JSBoolean> {
  static bool NativeValue(v8::Isolate* isolate,
                          v8::Local<v8::Value> value,
                          ExceptionState& exception_state) {
    if (!ArgItem<JSBoolean>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not boolean.");
      return {};
    }
    return value->IsTrue();
  }
};
template <>
struct NativeValueTraits<bool> : NativeValueTraitsBase<bool> {
  static bool NativeValue(v8::Isolate* isolate,
                          v8::Local<v8::Value> value,
                          ExceptionState& exception_state) {
    if (!ArgItem<bool>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not boolean.");
      return {};
    }
    return value->IsTrue();
  }
};

// string
template <>
struct NativeValueTraits<JSString> : NativeValueTraitsBase<JSString> {
  static embd::String NativeValue(v8::Isolate* isolate,
                                  v8::Local<v8::Value> value,
                                  ExceptionState& exception_state) {
    if (!ArgItem<JSString>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not string.");
      return {};
    }
    return *v8::String::Utf8Value{isolate, value};
  }
};
template <>
struct NativeValueTraits<embd::String> : NativeValueTraitsBase<embd::String> {
  static embd::String NativeValue(v8::Isolate* isolate,
                                  v8::Local<v8::Value> value,
                                  ExceptionState& exception_state) {
    if (!ArgItem<embd::String>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not string.");
      return {};
    }
    return *v8::String::Utf8Value{isolate, value};
  }
};

// number
template <>
struct NativeValueTraits<JSNumber> : NativeValueTraitsBase<JSNumber> {
  static double NativeValue(v8::Isolate* isolate,
                            v8::Local<v8::Value> value,
                            ExceptionState& exception_state) {
    if (!ArgItem<JSNumber>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not number.");
      return {};
    }
    return value.As<v8::Number>()->Value();
  }
};

// double
template <>
struct NativeValueTraits<JSDouble> : NativeValueTraitsBase<JSDouble> {
  static double NativeValue(v8::Isolate* isolate,
                            v8::Local<v8::Value> value,
                            ExceptionState& exception_state) {
    if (!ArgItem<JSDouble>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not double.");
      return {};
    }
    return value.As<v8::Number>()->Value();
  }
};
template <>
struct NativeValueTraits<double> : NativeValueTraitsBase<double> {
  static double NativeValue(v8::Isolate* isolate,
                            v8::Local<v8::Value> value,
                            ExceptionState& exception_state) {
    if (!ArgItem<double>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not double.");
      return {};
    }
    return value.As<v8::Number>()->Value();
  }
};

// int16
template <>
struct NativeValueTraits<JSInt16> : NativeValueTraitsBase<JSInt16> {
  static int16_t NativeValue(v8::Isolate* isolate,
                             v8::Local<v8::Value> value,
                             ExceptionState& exception_state) {
    if (!ArgItem<JSInt16>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not int16.");
      return {};
    }
    return value.As<v8::Int32>()->Value();
  }
};
template <>
struct NativeValueTraits<int16_t> : NativeValueTraitsBase<int16_t> {
  static int16_t NativeValue(v8::Isolate* isolate,
                             v8::Local<v8::Value> value,
                             ExceptionState& exception_state) {
    if (!ArgItem<int16_t>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint16.");
      return {};
    }
    return value.As<v8::Int32>()->Value();
  }
};

// uint16
template <>
struct NativeValueTraits<JSUint16> : NativeValueTraitsBase<JSUint16> {
  static uint16_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<JSUint16>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint16.");
      return {};
    }
    return value.As<v8::Uint32>()->Value();
  }
};
template <>
struct NativeValueTraits<uint16_t> : NativeValueTraitsBase<uint16_t> {
  static uint16_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<uint16_t>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint16.");
      return {};
    }
    return value.As<v8::Uint32>()->Value();
  }
};

// int32
template <>
struct NativeValueTraits<JSInt32> : NativeValueTraitsBase<JSInt32> {
  static int32_t NativeValue(v8::Isolate* isolate,
                             v8::Local<v8::Value> value,
                             ExceptionState& exception_state) {
    if (!ArgItem<JSInt32>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not int32.");
      return {};
    }
    return value.As<v8::Int32>()->Value();
  }
};
template <>
struct NativeValueTraits<int32_t> : NativeValueTraitsBase<int32_t> {
  static int32_t NativeValue(v8::Isolate* isolate,
                             v8::Local<v8::Value> value,
                             ExceptionState& exception_state) {
    if (!ArgItem<int32_t>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint32.");
      return {};
    }
    return value.As<v8::Int32>()->Value();
  }
};

// uint32
template <>
struct NativeValueTraits<JSUint32> : NativeValueTraitsBase<JSUint32> {
  static uint32_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<JSUint32>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint32.");
      return {};
    }
    return value.As<v8::Uint32>()->Value();
  }
};
template <>
struct NativeValueTraits<uint32_t> : NativeValueTraitsBase<uint32_t> {
  static uint32_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<uint32_t>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint32.");
      return {};
    }
    return value.As<v8::Uint32>()->Value();
  }
};

// int64
template <>
struct NativeValueTraits<JSInt64> : NativeValueTraitsBase<JSInt64> {
  static int64_t NativeValue(v8::Isolate* isolate,
                             v8::Local<v8::Value> value,
                             ExceptionState& exception_state) {
    if (!ArgItem<JSInt64>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not int64.");
      return {};
    }
    return value.As<v8::Int32>()->Value();
  }
};
template <>
struct NativeValueTraits<int64_t> : NativeValueTraitsBase<int64_t> {
  static int64_t NativeValue(v8::Isolate* isolate,
                             v8::Local<v8::Value> value,
                             ExceptionState& exception_state) {
    if (!ArgItem<int64_t>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not int64.");
      return {};
    }
    return value.As<v8::Int32>()->Value();
  }
};

// uint64
template <>
struct NativeValueTraits<JSUint64> : NativeValueTraitsBase<JSUint64> {
  static uint64_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<JSUint64>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint64.");
      return {};
    }
    return value.As<v8::Uint32>()->Value();
  }
};
template <>
struct NativeValueTraits<uint64_t> : NativeValueTraitsBase<uint64_t> {
  static uint64_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<uint64_t>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint64.");
      return {};
    }
    return value.As<v8::Uint32>()->Value();
  }
};

// array
template <typename T>
struct NativeValueTraits<JSArray<T>> : NativeValueTraitsBase<JSArray<T>> {
  static uint64_t NativeValue(v8::Isolate* isolate,
                              v8::Local<v8::Value> value,
                              ExceptionState& exception_state) {
    if (!ArgItem<JSArray<T>>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint64.");
      return {};
    }
    return {};
  }
};
template <typename T>
struct NativeValueTraits<std::vector<T>>
    : NativeValueTraitsBase<std::vector<T>> {
  static std::vector<T> NativeValue(v8::Isolate* isolate,
                                    v8::Local<v8::Value> value,
                                    ExceptionState& exception_state) {
    if (!ArgItem<std::vector<T>>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not uint64.");
      return {};
    }

    v8::Local<v8::Array> v8_array{value.As<v8::Array>()};
    std::vector<T> array;
    array.reserve(v8_array->Length());
    for (int i{0}; i < v8_array->Length(); i++) {
      v8::Local<v8::Value> elem{
          v8_array->Get(isolate->GetCurrentContext(), i).ToLocalChecked()};
      array.push_back(V8GetArgValue<std::remove_pointer_t<T>>(isolate, elem));
    }
    return array;
  }
};

// object
template <typename T>
  requires(std::derived_from<T, ScriptWrappable>)
struct NativeValueTraits<T> : NativeValueTraitsBase<T> {
  static T* NativeValue(v8::Isolate* isolate,
                        v8::Local<v8::Value> value,
                        ExceptionState& exception_state) {
    if (!ArgItem<T>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not script wrapperable.");
      return {};
    }
    if (V8PerIsolateData::From(isolate)->HasInstance(
            T::GetStaticWrapperTypeInfo(), value)) {
#if V8_AT_LEAST(13, 0, 0)
      return v8::Object::Unwrap<T>(
          isolate, value.As<v8::Object>(),
          v8::CppHeapPointerTagRange{
              T::GetStaticWrapperTypeInfo()->this_tag,
              T::GetStaticWrapperTypeInfo()->max_subclass_tag});
#else
      return GetInternalField<T, kV8DOMWrapperObjectIndex>(
          value.As<v8::Object>());
#endif
    }
    return nullptr;
  }
};
template <typename T>
  requires(std::derived_from<T, DictionaryBase>)
struct NativeValueTraits<T> : NativeValueTraitsBase<T> {
  static T* NativeValue(v8::Isolate* isolate,
                        v8::Local<v8::Value> value,
                        ExceptionState& exception_state) {
    if (!ArgItem<T>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not object.");
      return {};
    }
    return T::Create(ScriptState::ForCurrentRealm(isolate), value);
  }
};

// function
template <typename T>
  requires(std::derived_from<T, CallbackFunctionBase>)
struct NativeValueTraits<T> : NativeValueTraitsBase<T> {
  static T* NativeValue(v8::Isolate* isolate,
                        v8::Local<v8::Value> value,
                        ExceptionState& exception_state) {
    if (!ArgItem<T>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not function.");
      return {};
    }
    return embd::MakeThreadCppgcObject<T>(value.As<v8::Object>());
  }
};

// any
template <>
struct NativeValueTraits<JSAny> : NativeValueTraitsBase<JSAny> {
  static ScriptValue NativeValue(v8::Isolate* isolate,
                                 v8::Local<v8::Value> value,
                                 ExceptionState& exception_state) {
    if (!ArgItem<JSAny>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not any value.");
      return {};
    }
    return {isolate, value};
  }
};

template <>
struct NativeValueTraits<ScriptValue> : NativeValueTraitsBase<ScriptValue> {
  static ScriptValue NativeValue(v8::Isolate* isolate,
                                 v8::Local<v8::Value> value,
                                 ExceptionState& exception_state) {
    if (!ArgItem<ScriptValue>::Check(isolate, value)) {
      exception_state.ThrowTypeError("the arg is not function.");
      return {};
    }
    return {isolate, value};
  }
};

}  // namespace embd
