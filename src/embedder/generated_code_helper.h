#pragma once

#include <v8.h>

#include <span>
#include <type_traits>

#include "embedder/script_wrappable.h"
#include "embedder/type_custom.h"
#include "embedder/v8_binding.h"
#include "embedder/v8_interface_bridge.h"
#include "v8-primitive.h"

namespace embd {

struct WrapperTypeInfo;

inline void IllegalConstructCallback(
    const v8::FunctionCallbackInfo<v8::Value>& info);

enum Dependence : int32_t {
  kConstruct = 1 << 0,
  kPrototype = 1 << 1,
  kInstance = 1 << 2
};
struct ConstructConfig {
  const char* name{""};
  int length{0};
  v8::FunctionCallback callback{nullptr};
};
struct AttributeConfig {
  const char* name{""};
  v8::FunctionCallback get_callback{nullptr};
  v8::FunctionCallback set_callback{nullptr};
  v8::PropertyAttribute propertyAttribute;
  Dependence dep{Dependence::kPrototype};
  v8::SideEffectType sideEffectType{v8::SideEffectType::kHasNoSideEffect};
};
struct StaticAttributeConfig {
  const char* name{""};
  int value;
  v8::PropertyAttribute propertyAttribute;
  Dependence dep{Dependence::kPrototype};
};
struct OperationConfig {
  const char* name{""};
  int length{0};
  v8::FunctionCallback callback{nullptr};
  v8::PropertyAttribute propertyAttribute;
  Dependence dep{Dependence::kPrototype};
  v8::SideEffectType sideEffectType = v8::SideEffectType::kHasNoSideEffect;
};
struct ExposedConstructConfig {
  const char* name{""};
  v8::AccessorNameGetterCallback callback{nullptr};
  Dependence dep{Dependence::kPrototype};
};

void SetupIDLInterfaceTemplate(v8::Isolate* isolate,
                               const v8::Local<v8::Template> interface_template,
                               const ConstructConfig& constructor);

void InstallAttributes(v8::Isolate* isolate,
                       const v8::Local<v8::Template> interface_template,
                       const v8::Local<v8::Signature> signature,
                       const std::span<const AttributeConfig> attributes);

void InstallStaticAttributes(
    v8::Isolate* isolate,
    const v8::Local<v8::Template> interface_template,
    v8::Local<v8::Signature> signature,
    const std::span<const StaticAttributeConfig> attributes);

void InstallOperations(v8::Isolate* isolate,
                       const v8::Local<v8::Template> interface_template,
                       const v8::Local<v8::Signature> signature,
                       const std::span<const OperationConfig> operations);

void InstallExposedConstructs(
    v8::Isolate* isolate,
    const v8::Local<v8::Template> interface_template,
    std::span<const ExposedConstructConfig> exposedConstructs);

void ObjectAddFunction(const v8::Local<v8::Object> target,
                       const char* name,
                       const int length,
                       const v8::FunctionCallback callback);

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, v8::Local<v8::Value> value) {
  info.GetReturnValue().Set(value);
}

template <typename CallbackInfo, typename T>
  requires(std::is_base_of_v<embd::ScriptWrappable, T>)
void V8SetReturnValue(const CallbackInfo& info, T* value = nullptr) {
  if (value) {
    info.GetReturnValue().Set(value->V8Object(info.GetIsolate()));
    return;
  }
  info.GetReturnValue().SetNull();
}
template <typename V8T, typename CallbackInfo, typename T = V8T::NativeType>
  requires(std::is_base_of_v<embd::ScriptWrappable, T>)
T* V8GetArgValue(const CallbackInfo& info, const v8::Local<v8::Value>& value) {
  return V8InterfaceBridge<V8T, T>::ToWrappable(info.GetIsolate(), value);
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, embd::String& value) {
  info.GetReturnValue().Set(
      embd::MakeExternalString(info.GetIsolate(), std::move(value)));
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, embd::String>)
embd::String V8GetArgValue(const CallbackInfo& info,
                           const v8::Local<v8::Value>& value) {
  v8::String::Utf8Value utf8{info.GetIsolate(), value};
  return *utf8;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, std::nullptr_t) {
  info.GetReturnValue().SetNull();
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, std::nullptr_t>)
std::nullptr_t V8GetArgValue(const CallbackInfo& info,
                             const v8::Local<v8::Value>& value) {
  return nullptr;
}

// Primitive types
template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, bool value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, bool>)
bool V8GetArgValue(const CallbackInfo& info,
                   const v8::Local<v8::Value>& value) {
  return value->IsTrue();
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, int16_t value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, int16_t>)
int16_t V8GetArgValue(const CallbackInfo& info,
                      const v8::Local<v8::Value>& value) {
  if (value->IsInt32()) {
    return value.As<v8::Int32>()->Value();
  }
  return 0;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, uint16_t value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, uint16_t>)
uint16_t V8GetArgValue(const CallbackInfo& info,
                       const v8::Local<v8::Value>& value) {
  if (value->IsUint32()) {
    return value.As<v8::Uint32>()->Value();
  }
  return 0;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, int32_t value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, int32_t>)
int32_t V8GetArgValue(const CallbackInfo& info,
                      const v8::Local<v8::Value>& value) {
  if (value->IsInt32()) {
    return value.As<v8::Int32>()->Value();
  }
  return 0;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, uint32_t value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, uint32_t>)
uint32_t V8GetArgValue(const CallbackInfo& info,
                       const v8::Local<v8::Value>& value) {
  if (value->IsUint32()) {
    return value.As<v8::Uint32>()->Value();
  }
  return 0;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, int64_t value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, int64_t>)
int64_t V8GetArgValue(const CallbackInfo& info,
                      const v8::Local<v8::Value>& value) {
  if (value->IsBigInt()) {
    return value.As<v8::BigInt>()->Int64Value();
  }
  return 0;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, uint64_t value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, uint64_t>)
uint64_t V8GetArgValue(const CallbackInfo& info,
                       const v8::Local<v8::Value>& value) {
  if (value->IsBigInt()) {
    return value.As<v8::BigInt>()->Uint64Value();
  }
  return 0;
}

template <typename CallbackInfo>
void V8SetReturnValue(const CallbackInfo& info, double value) {
  info.GetReturnValue().Set(value);
}
template <typename T, typename CallbackInfo>
  requires(std::is_same_v<T, double>)
double V8GetArgValue(const CallbackInfo& info,
                     const v8::Local<v8::Value>& value) {
  if (value->IsNumber()) {
    return value.As<v8::Number>()->Value();
  }
  return 0.f;
}

void SetupIDLInterfaceTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> instance_template,
    v8::Local<v8::ObjectTemplate> prototype_template,
    v8::Local<v8::FunctionTemplate> interface_template,
    v8::Local<v8::FunctionTemplate> parent_interface_template);

void SetupIDLNamespaceTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> interface_template);

void SetupIDLCallbackInterfaceTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::FunctionTemplate> interface_template);

void SetupIDLObservableArrayBackingListTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> instance_template,
    v8::Local<v8::FunctionTemplate> interface_template);

void SetupIDLSyncIteratorTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> instance_template,
    v8::Local<v8::ObjectTemplate> prototype_template,
    v8::Local<v8::FunctionTemplate> interface_template,
    v8::Intrinsic parent_intrinsic_prototype,
    const char* class_string);

}  // namespace embd
