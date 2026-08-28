#pragma once

#include "embedder/v8_interface_bridge.h"
#include "embedder/wrapper_type_info.h"

namespace qtv8 {

class Kitchen;

class V8Kitchen final : public embd::V8InterfaceBridge<V8Kitchen, Kitchen> {
 public:
  static constexpr const embd::WrapperTypeInfo* GetWrapperTypeInfo() {
    return &wrapper_type_info_;
  }

#if V8_AT_LEAST(13, 0, 0)
  static constexpr v8::CppHeapPointerTag kThisTag{
      static_cast<v8::CppHeapPointerTag>(10)};
  static constexpr v8::CppHeapPointerTag kMaxSubclassTag{
      static_cast<v8::CppHeapPointerTag>(10)};
  static constexpr v8::CppHeapPointerTagRange kTagRange{
      v8::CppHeapPointerTagRange{kThisTag, kMaxSubclassTag}};
#endif

  static void InstallInterfaceTemplate(
      v8::Isolate* isolate,
      v8::Local<v8::Template> interface_template);
  static void InstallContextDependentProperties(
      v8::Isolate* isolate,
      v8::Local<v8::Context> context,
      v8::Local<v8::Object> instance_object,
      v8::Local<v8::Object> prototype_object,
      v8::Local<v8::Object> interface_object,
      v8::Local<v8::Template> interface_template);

 private:
  friend class Kitchen;
  static const embd::WrapperTypeInfo wrapper_type_info_;
};

std::span<const intptr_t> GetRefTableOfV8Kitchen();

}  // namespace qtv8
