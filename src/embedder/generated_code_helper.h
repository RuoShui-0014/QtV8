#pragma once

#include <v8.h>

#include <cstdint>
#include <span>

namespace embd {

struct WrapperTypeInfo;

enum Dependence : uint32_t {
  kConstruct = 1 << 0,
  kPrototype = 1 << 1,
  kInstance = 1 << 2
};
struct ConstructConfig {
  const char* name{""};
  int length{0};
  v8::FunctionCallback callback{nullptr};
};
struct ConstantsConfig {
  const char* name{""};
  int64_t value;
  Dependence dep{Dependence::kPrototype};
};
struct AttributeConfig {
  const char* name{""};
  v8::FunctionCallback get_callback{nullptr};
  v8::FunctionCallback set_callback{nullptr};
  v8::PropertyAttribute propertyAttribute;
  Dependence dep{Dependence::kPrototype};
  v8::SideEffectType sideEffectType{v8::SideEffectType::kHasNoSideEffect};
};
struct OperationConfig {
  const char* name{""};
  int length{0};
  v8::FunctionCallback callback{nullptr};
  v8::PropertyAttribute propertyAttribute;
  Dependence dep{Dependence::kPrototype};
  v8::SideEffectType sideEffectTyp{v8::SideEffectType::kHasSideEffect};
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

void InstallConstants(v8::Isolate* isolate,
                      const v8::Local<v8::Template> interface_template,
                      v8::Local<v8::Signature> signature,
                      const std::span<const ConstantsConfig> attributes);

void InstallOperations(v8::Isolate* isolate,
                       const v8::Local<v8::Template> interface_template,
                       const v8::Local<v8::Signature> signature,
                       const std::span<const OperationConfig> operations);

void InstallExposedConstructs(
    v8::Isolate* isolate,
    const v8::Local<v8::Template> interface_template,
    std::span<const ExposedConstructConfig> exposedConstructs);

void InstallExposedConstructs(
    v8::Isolate* isolate,
    v8::Local<v8::Object> instance_object,
    v8::Local<v8::Object> prototype_object,
    v8::Local<v8::Object> interface_object,
    v8::Local<v8::Signature> signature,
    std::span<const ExposedConstructConfig> exposedConstructs);

void ObjectAddFunction(const v8::Local<v8::Object> target,
                       const char* name,
                       const int length,
                       const v8::FunctionCallback callback);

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
