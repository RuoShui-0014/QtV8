#pragma once

#include <v8.h>

#include "embedder/wrapper_type_info.h"

namespace embedder {

inline v8::Local<v8::String> V8String(
    const char* string,
    const v8::NewStringType type = v8::NewStringType::kNormal) {
  v8::Isolate* isolate{v8::Isolate::GetCurrent()};
  if (!string || string[0] == '\0') {
    return v8::String::Empty(isolate);
  }
  return v8::String::NewFromOneByte(
             isolate, reinterpret_cast<const uint8_t*>(string), type)
      .ToLocalChecked();
}
inline v8::Local<v8::String> V8String(
    v8::Isolate* isolate,
    const char* string,
    const v8::NewStringType type = v8::NewStringType::kNormal) {
  if (!string || string[0] == '\0') {
    return v8::String::Empty(isolate);
  }
  return v8::String::NewFromOneByte(
             isolate, reinterpret_cast<const uint8_t*>(string), type)
      .ToLocalChecked();
}

inline v8::Local<v8::String> V8AtomicString(v8::Isolate* isolate,
                                            const char* string) {
  if (!string || string[0] == '\0') {
    return v8::String::Empty(isolate);
  }
  return v8::String::NewFromOneByte(
             isolate, reinterpret_cast<const uint8_t*>(string),
             v8::NewStringType::kInternalized, static_cast<int>(strlen(string)))
      .ToLocalChecked();
}

template <typename T>
v8::Local<v8::ObjectTemplate> GetPrototypeTemplate(v8::Isolate* isolate) {
  return T::GetWrapperTypeInfo()
      ->GetV8ClassTemplate(isolate)
      .template As<v8::FunctionTemplate>()
      ->PrototypeTemplate();
}
template <typename T>
v8::Local<v8::ObjectTemplate> GetInstanceTemplate(v8::Isolate* isolate) {
  return T::GetWrapperTypeInfo()
      ->GetV8ClassTemplate(isolate)
      .template As<v8::FunctionTemplate>()
      ->InstanceTemplate();
}

inline v8::Local<v8::Value> GetExposedInterfaceObject(
    v8::Isolate* isolate,
    const v8::Local<v8::Object> creation_context,
    const WrapperTypeInfo* wrapper_type_info) {
  const v8::Local function_template{
      wrapper_type_info->GetV8ClassTemplate(isolate)
          .As<v8::FunctionTemplate>()};
  const v8::Local context{creation_context->GetCreationContextChecked()};
  return function_template->GetFunction(context).ToLocalChecked();
}

template <typename V8T>
v8::Local<v8::Function> NewFunction(v8::Isolate* isolate,
                                    const v8::Local<v8::Context> context) {
  const v8::Local<v8::FunctionTemplate> handle_template{
      V8T::GetWrapperTypeInfo()
          ->GetV8ClassTemplate(isolate)
          .template As<v8::FunctionTemplate>()};
  v8::Local<v8::Function> function;
  if (handle_template->GetFunction(context).ToLocal(&function)) {
    return function;
  }
  return {};
}

template <typename V8T, typename Wrappable>
v8::Local<v8::Object> NewTemplateInstance(
    v8::Isolate* isolate,
    const v8::Local<v8::Context> context,
    const WrapperTypeInfo* wrapper_type_info,
    Wrappable* wrappable) {
  const v8::Local<v8::FunctionTemplate> handle_template{
      V8T::GetWrapperTypeInfo()
          ->GetV8ClassTemplate(isolate)
          .template As<v8::FunctionTemplate>()};
  v8::Local<v8::Object> target{};
  if (handle_template->InstanceTemplate()->NewInstance(context).ToLocal(
          &target)) {
    wrappable->AssociateWithWrapper(isolate, wrapper_type_info, target);
  }
  return target;
}

template <typename V8T>
bool IsInstance(v8::Isolate* isolate, const v8::Local<v8::Value> target) {
  const v8::Local<v8::FunctionTemplate> handle_template{
      V8T::GetWrapperTypeInfo()
          ->GetV8ClassTemplate(isolate)
          .template As<v8::FunctionTemplate>()};
  return handle_template->HasInstance(target);
}

}  // namespace embedder
