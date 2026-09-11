#pragma once

#include <v8.h>

#include <concepts>
#include <cstdint>
#include <type_traits>
#include <vector>

#include "embedder/callback_function_base.h"
#include "embedder/dictionary_base.h"
#include "embedder/script_promise.h"
#include "embedder/script_state.h"
#include "embedder/script_value.h"
#include "embedder/script_wrappable.h"
#include "embedder/v8_binding.h"
#include "embedder/v8_per_isolate_data.h"
#include "embedder/v8_traits.h"

namespace embd {

struct V8ReturnValue {
  V8ReturnValue() = delete;
  V8ReturnValue(const V8ReturnValue&) = delete;
  V8ReturnValue& operator=(const V8ReturnValue&) = delete;
  void* operator new(size_t) = delete;
  void* operator new(size_t, void*) = delete;
  // Support compile-time overload resolution by making each value have its
  // own type.

  // Applies strict typing to IDL primitive types.
  template <typename T>
  struct PrimitiveType {};

  // Nullable or not
  enum NonNullable { kNonNullable };
  enum Nullable { kNullable };

  // The return value can be a cross origin object.
  enum MaybeCrossOrigin { kMaybeCrossOrigin };

  // Returns the exposed object of the given type.
  enum InterfaceObject { kInterfaceObject };
  enum NamespaceObject { kNamespaceObject };

  // Selects the appropriate receiver from which e.g. the creation context can
  // be retrieved.
  static v8::Local<v8::Object> GetReceiver(
      const v8::FunctionCallbackInfo<v8::Value>& info) {
    return info.This();
  }
  static v8::Local<v8::Object> GetReceiver(
      const v8::PropertyCallbackInfo<v8::Value>& info) {
    return info.Holder();
  }
};

// embd::DictionaryBase
template <typename T, typename CallbackInfo>
  requires(std::is_base_of_v<DictionaryBase, T>)
void V8SetReturnValue(const CallbackInfo& info, T* value) {
  if (!value) [[unlikely]] {
    info.GetReturnValue().SetNull();
    return;
  }
  ScriptState* script_state{
      ScriptState::ForRelevantRealm(info.GetIsolate(), info.This())};
  info.GetReturnValue().Set(value->ToV8(script_state));
}
template <typename T>
  requires(std::is_base_of_v<DictionaryBase, T>)
T* V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsNullOrUndefined()) {
    return nullptr;
  }
  return T::Create(ScriptState::ForCurrentRealm(isolate), value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_base_of_v<DictionaryBase, T>)
T* V8GetArgValue(const CallbackInfo& info, const v8::Local<v8::Value>& value) {
  // 与 isolate 重载一致: 可空('?')参数传 JS null/undefined 时返回 nullptr。
  if (value->IsNullOrUndefined()) {
    return nullptr;
  }
  return T::Create(
      ScriptState::ForRelevantRealm(info.GetIsolate(), info.This()), value);
}

// embd::ScriptWrappable
template <typename CallbackInfo, typename T>
  requires(std::derived_from<T, embd::ScriptWrappable>)
void V8SetReturnValue(const CallbackInfo& info, T* value = nullptr) {
  if (!value) [[unlikely]] {
    info.GetReturnValue().SetNull();
    return;
  }
  info.GetReturnValue().Set(value->ToV8(info.GetIsolate()));
}
template <typename T>
  requires(std::derived_from<T, embd::ScriptWrappable>)
T* V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsNullOrUndefined()) {
    return nullptr;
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
template <typename T, typename CallbackInfo>
  requires(std::derived_from<T, embd::ScriptWrappable>)
T* V8GetArgValue(const CallbackInfo& info, const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// embd::CallbackFunctionBase
template <typename CallbackInfo, typename T>
  requires(std::derived_from<T, embd::CallbackFunctionBase>)
void V8SetReturnValue(const CallbackInfo& info, T* value = nullptr) {
  if (!value) [[unlikely]] {
    info.GetReturnValue().SetNull();
    return;
  }
  info.GetReturnValue().Set(value->CallbackObject());
}
template <typename T>
  requires(std::derived_from<T, embd::CallbackFunctionBase>)
T* V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsNullOrUndefined()) {
    return nullptr;
  }
  return embd::MakeThreadCppgcObject<T>(value.As<v8::Object>());
}
template <typename T, typename CallbackInfo>
  requires(std::derived_from<T, embd::CallbackFunctionBase>)
T* V8GetArgValue(const CallbackInfo& info, const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// embd::ScriptPromise<T>
template <typename CallbackInfo, typename T>
void V8SetReturnValue(const CallbackInfo& info, const ScriptPromise<T>& value) {
  info.GetReturnValue().Set(value.V8Promise());
}

// 生成的 IDL 联合类型(embd::UnionBase 子类, 见 idl_gen_cpp 的 v8_union_*):
// 返回时用联合自身的 ToV8() 取当前成员值; 空指针(null 态)返回 JS null。
template <typename CallbackInfo, typename T>
  requires(std::derived_from<T, embd::UnionBase>)
void V8SetReturnValue(const CallbackInfo& info, const T* value) {
  if (!value) [[unlikely]] {
    info.GetReturnValue().SetNull();
    return;
  }
  ScriptState* script_state{
      ScriptState::ForRelevantRealm(info.GetIsolate(), info.This())};
  info.GetReturnValue().Set(value->ToV8(script_state));
}
// 联合类型参数: 检查阶段(ArgItem<T>::Check -> T::Check)已保证值能转换;
// 可空联合参数('HeadersInit?')的 JS null/undefined 转成 nullptr。
template <typename T>
  requires(std::derived_from<T, embd::UnionBase>)
T* V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsNullOrUndefined()) {
    return nullptr;
  }
  return T::Create(isolate, value);
}
template <typename T, typename CallbackInfo>
  requires(std::derived_from<T, embd::UnionBase>)
T* V8GetArgValue(const CallbackInfo& info, const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// embd::ScriptValue
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, embd::ScriptValue>)
void V8SetReturnValue(const CallbackInfo& info, T value) {
  if (value.IsEmpty()) {
    return;
  }
  info.GetReturnValue().Set(value.V8Value());
}
template <typename T>
  requires(std::is_same_v<T, embd::ScriptValue>)
embd::ScriptValue V8GetArgValue(v8::Isolate* isolate,
                                const v8::Local<v8::Value>& value) {
  return embd::ScriptValue{isolate, value};
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, embd::ScriptValue>)
embd::ScriptValue V8GetArgValue(const CallbackInfo& info,
                                const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// embd::String
template <typename CallbackInfo, typename T, typename... ExtraArgs>
  requires(std::is_same_v<T, embd::String>)
void V8SetReturnValue(const CallbackInfo& info,
                      const T& value,
                      ExtraArgs... extra_args) {
  constexpr bool is_nullable =
      std::disjunction_v<std::is_same<ExtraArgs, V8ReturnValue::Nullable>...>;
  if constexpr (is_nullable) {
    if (value.IsNull()) {
      info.GetReturnValue().SetNull();
      return;
    } else if (value.empty()) {
      info.GetReturnValue().SetEmptyString();
      return;
    }
  } else {
    if (value.IsNull() || value.empty()) {
      info.GetReturnValue().SetEmptyString();
      return;
    }
  }
  info.GetReturnValue().Set(embd::V8String(info.GetIsolate(), value));
}
template <typename T>
  requires(std::is_same_v<T, embd::String>)
embd::String V8GetArgValue(v8::Isolate* isolate,
                           const v8::Local<v8::Value>& value) {
  // 可空('?')参数: JS null/undefined 转成 embd::String 的 Null 态
  // (非可空参数在检查阶段已被 ArgItem 拒绝, 不会走到这里)。
  if (value->IsNullOrUndefined()) {
    return embd::String{nullptr};
  }
  v8::String::Utf8Value utf8{isolate, value};
  return *utf8;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, embd::String>)
embd::String V8GetArgValue(const CallbackInfo& info,
                           const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// JSUndefined
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, JSUndefined> || std::is_same_v<T, void>)
void V8SetReturnValue(const CallbackInfo& info, T) {
  info.GetReturnValue().SetUndefined();
}
template <typename T>
  requires(std::is_same_v<T, JSUndefined> || std::is_same_v<T, void>)
JSUndefined V8GetArgValue(v8::Isolate* isolate,
                          const v8::Local<v8::Value>& value) {
  return {};
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, JSUndefined>)
JSUndefined V8GetArgValue(const CallbackInfo& info,
                          const v8::Local<v8::Value>& value) {
  return {};
}

// std::nullptr_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, void>)
void V8SetReturnValue(const CallbackInfo& info, T*) {
  info.GetReturnValue().SetNull();
}
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, JSNull>)
void V8SetReturnValue(const CallbackInfo& info, T) {
  info.GetReturnValue().SetNull();
}
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, std::nullptr_t>)
void V8SetReturnValue(const CallbackInfo& info, T) {
  info.GetReturnValue().SetNull();
}
template <typename T>
  requires(std::is_same_v<T, std::nullptr_t>)
std::nullptr_t V8GetArgValue(v8::Isolate* isolate,
                             const v8::Local<v8::Value>& value) {
  return nullptr;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, std::nullptr_t>)
std::nullptr_t V8GetArgValue(const CallbackInfo& info,
                             const v8::Local<v8::Value>& value) {
  return nullptr;
}

// bool
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, bool>)
void V8SetReturnValue(const CallbackInfo& info, const T value) {
  info.GetReturnValue().Set(value);
}
template <typename T>
  requires(std::is_same_v<T, bool>)
bool V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  return value->IsTrue();
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, bool>)
bool V8GetArgValue(const CallbackInfo& info,
                   const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// double
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, double>)
void V8SetReturnValue(const CallbackInfo& info, const T value) {
  info.GetReturnValue().Set(value);
}
template <typename T>
  requires(std::is_same_v<T, double>)
double V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsNumber()) {
    return value.As<v8::Number>()->Value();
  }
  return 0.f;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, double>)
double V8GetArgValue(const CallbackInfo& info,
                     const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// int16_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, int16_t>)
void V8SetReturnValue(const CallbackInfo& info, const T value) {
  info.GetReturnValue().Set(value);
}
template <typename T>
  requires(std::is_same_v<T, int16_t>)
int16_t V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsInt32()) {
    return value.As<v8::Int32>()->Value();
  }
  return 0;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, int16_t>)
int16_t V8GetArgValue(const CallbackInfo& info,
                      const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// uint16_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, uint16_t>)
void V8SetReturnValue(const CallbackInfo& info, const T value) {
  info.GetReturnValue().Set(value);
}
template <typename T>
  requires(std::is_same_v<T, uint16_t>)
uint16_t V8GetArgValue(v8::Isolate* isolate,
                       const v8::Local<v8::Value>& value) {
  if (value->IsUint32()) {
    return value.As<v8::Uint32>()->Value();
  }
  return 0;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, uint16_t>)
uint16_t V8GetArgValue(const CallbackInfo& info,
                       const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// int32_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, int32_t>)
void V8SetReturnValue(const CallbackInfo& info, const T value) {
  info.GetReturnValue().Set(value);
}
template <typename T>
  requires(std::is_same_v<T, int32_t>)
int32_t V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsInt32()) {
    return value.As<v8::Int32>()->Value();
  }
  return 0;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, int32_t>)
int32_t V8GetArgValue(const CallbackInfo& info,
                      const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// uint32_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, uint32_t>)
void V8SetReturnValue(const CallbackInfo& info, const T value) {
  info.GetReturnValue().Set(value);
}
template <typename T>
  requires(std::is_same_v<T, uint32_t>)
uint32_t V8GetArgValue(v8::Isolate* isolate,
                       const v8::Local<v8::Value>& value) {
  if (value->IsUint32()) {
    return value.As<v8::Uint32>()->Value();
  }
  return 0;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, uint32_t>)
uint32_t V8GetArgValue(const CallbackInfo& info,
                       const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// int64_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, int64_t>)
void V8SetReturnValue(const CallbackInfo& info, T value) {
#if V8_AT_LEAST(13, 0, 0)
  info.GetReturnValue().Set(value);
#else
  info.GetReturnValue().Set(v8::BigInt::New(info.GetIsolate(), value));
#endif
}
template <typename T>
  requires(std::is_same_v<T, int64_t>)
int64_t V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (value->IsInt32()) {
    return value.As<v8::Int32>()->Value();
  }
  return 0;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, int64_t>)
int64_t V8GetArgValue(const CallbackInfo& info,
                      const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// uint64_t
template <typename CallbackInfo, typename T>
  requires(std::is_same_v<T, uint64_t>)
void V8SetReturnValue(const CallbackInfo& info, T value) {
#if V8_AT_LEAST(13, 0, 0)
  info.GetReturnValue().Set(value);
#else
  info.GetReturnValue().Set(v8::BigInt::New(info.GetIsolate(), value));
#endif
}
template <typename T>
  requires(std::is_same_v<T, uint64_t>)
uint64_t V8GetArgValue(v8::Isolate* isolate,
                       const v8::Local<v8::Value>& value) {
  if (value->IsUint32()) {
    return value.As<v8::Uint32>()->Value();
  }
  return 0;
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, uint64_t>)
uint64_t V8GetArgValue(const CallbackInfo& info,
                       const v8::Local<v8::Value>& value) {
  return V8GetArgValue<T>(info.GetIsolate(), value);
}

// std::vector
template <typename T>
struct is_vector : std::false_type {};
template <typename T, typename Alloc>
struct is_vector<std::vector<T, Alloc>> : std::true_type {};
template <typename T>
inline constexpr bool is_vector_v = is_vector<T>::value;
template <typename CallbackInfo, typename T>
void V8SetReturnValue(const CallbackInfo& info, std::vector<T>& value) {
  auto* script_state{
      ScriptState::ForRelevantRealm(info.GetIsolate(), info.This())};
  v8::Local<v8::Object> v8_object{
      ToV8Traits<std::vector<T>>::ToV8(script_state, value)
          .template As<v8::Object>()};
  v8_object->SetIntegrityLevel(script_state->GetContext(),
                               v8::IntegrityLevel::kFrozen);
  info.GetReturnValue().Set(v8_object);
}
template <typename T, typename ElementType = T::value_type>
  requires(is_vector_v<T>)
T V8GetArgValue(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  v8::Local<v8::Array> v8_array{value.As<v8::Array>()};
  std::vector<ElementType> array;
  array.reserve(v8_array->Length());
  for (int i{0}; i < v8_array->Length(); i++) {
    v8::Local<v8::Value> elem{
        v8_array->Get(isolate->GetCurrentContext(), i).ToLocalChecked()};
    array.push_back(
        V8GetArgValue<std::remove_pointer_t<ElementType>>(isolate, elem));
  }
  return array;
}
template <typename T,
          typename CallbackInfo,
          typename ElementType = T::value_type>
  requires(is_vector_v<T>)
T V8GetArgValue(const CallbackInfo& info, const v8::Local<v8::Value>& value) {
  v8::Local<v8::Array> v8_array{value.As<v8::Array>()};
  std::vector<ElementType> array;
  array.reserve(v8_array->Length());
  for (int i{0}; i < v8_array->Length(); i++) {
    v8::Local<v8::Value> elem{
        v8_array->Get(info.GetIsolate()->GetCurrentContext(), i)
            .ToLocalChecked()};
    array.push_back(
        V8GetArgValue<std::remove_pointer_t<ElementType>>(info, elem));
  }
  return array;
}

// ... 参数个数不定
template <typename CallbackInfo>
std::vector<ScriptValue> V8GetVariadicArgValue(const CallbackInfo& info,
                                               int32_t start) {
  std::vector<embd::ScriptValue> variadic_args;
  variadic_args.reserve(info.Length() - start);
  for (int32_t i = start; i < info.Length(); i++) {
    variadic_args.push_back({info.GetIsolate(), info[i]});
  }
  return variadic_args;
}

// Nullable types
template <typename CallbackInfo, typename T, typename... ExtraArgs>
void V8SetReturnValue(const CallbackInfo& info,
                      std::optional<T> value,
                      ExtraArgs... extra_args) {
  if (value.has_value()) {
    V8SetReturnValue(info, value.value(),
                     std::forward<ExtraArgs>(extra_args)...);
  } else {
    info.GetReturnValue().SetNull();
  }
}

inline void V8SetReturnValue(const v8::PropertyCallbackInfo<v8::Array>& info,
                             const v8::Local<v8::Array>& value) {
  info.GetReturnValue().Set(value);
}

struct DescriptorData {
  bool writable{true};
  bool enumerable{true};
  bool configurable{true};
};

inline v8::Local<v8::Object> CreatePropertyDescriptorObject(
    v8::Isolate* isolate,
    const v8::PropertyDescriptor& desc) {
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  v8::Local<v8::Object> object{v8::Object::New(isolate)};

  auto add_property = [&](const char* name, v8::Local<v8::Value> value) {
    return object->CreateDataProperty(current_context, V8String(isolate, name),
                                      value);
  };
  auto add_property_bool = [&](const char* name, bool value) {
    return add_property(name, value ? v8::True(isolate) : v8::False(isolate));
  };

  bool result;
  if (desc.has_value()) {
    if (!(add_property("value", desc.value()).To(&result) &&
          add_property_bool("writable", desc.writable()).To(&result))) {
      return v8::Local<v8::Object>();
    }
  } else {
    if (!(add_property("get", desc.get()).To(&result) &&
          add_property("set", desc.set()).To(&result))) {
      return v8::Local<v8::Object>();
    }
  }
  if (!(add_property_bool("enumerable", desc.enumerable()).To(&result) &&
        add_property_bool("configurable", desc.configurable()).To(&result))) {
    return v8::Local<v8::Object>();
  }

  return object;
}

inline v8::Local<v8::Value> GetExposedInterfaceObject(
    v8::Isolate* isolate,
    const v8::Local<v8::Object> target,
    const WrapperTypeInfo* wrapper_type_info) {
  const v8::Local function_template{
      wrapper_type_info->GetV8FunctionTemplate(isolate)};
  const v8::Local context{target->GetCreationContextChecked()};
  return function_template->GetFunction(context).ToLocalChecked();
}

inline v8::Local<v8::Value> GetExposedNamespaceObject(
    v8::Isolate* isolate,
    const v8::Local<v8::Object> target,
    const WrapperTypeInfo* wrapper_type_info) {
  const v8::Local context{target->GetCreationContextChecked()};
  v8::Context::Scope v8_context_scope{context};
  v8::Local<v8::ObjectTemplate> namespace_template{
      wrapper_type_info->GetV8ClassTemplate(isolate).As<v8::ObjectTemplate>()};
  v8::Local<v8::Object> namespace_object{
      namespace_template->NewInstance(context).ToLocalChecked()};
  return namespace_object;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info,
                      const v8::PropertyDescriptor& value) {
  info.GetReturnValue().Set(
      CreatePropertyDescriptorObject(info.GetIsolate(), value));
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info,
                      const WrapperTypeInfo* wrapper_type_info,
                      V8ReturnValue::InterfaceObject) {
  info.GetReturnValue().Set(GetExposedInterfaceObject(
      info.GetIsolate(), info.Holder(), wrapper_type_info));
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info,
                      const WrapperTypeInfo* wrapper_type_info,
                      V8ReturnValue::NamespaceObject) {
  info.GetReturnValue().Set(GetExposedNamespaceObject(
      info.GetIsolate(), info.Holder(), wrapper_type_info));
}

}  // namespace embd
