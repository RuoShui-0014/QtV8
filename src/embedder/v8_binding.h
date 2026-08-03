#pragma once

#include <v8.h>

#include "embedder/type_custom.h"
#include "embedder/wrapper_type_info.h"
#include "v8-isolate.h"

namespace embd {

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
inline v8::Local<v8::String> V8String(
    v8::Isolate* isolate,
    const embd::String& string,
    const v8::NewStringType type = v8::NewStringType::kNormal) {
  return v8::String::NewFromOneByte(
             isolate, reinterpret_cast<const uint8_t*>(string.data()), type)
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

class StringResource8 : public v8::String::ExternalOneByteStringResource {
  v8::Isolate* isolate_{};
  embd::String string_;

 public:
  explicit StringResource8(v8::Isolate* isolate, embd::String string)
      : isolate_{isolate}, string_{string} {}
  ~StringResource8() override = default;

  const char* data() const override { return string_.data(); }

  size_t length() const override { return string_.length(); }
};

inline v8::Local<v8::String> MakeExternalString(v8::Isolate* isolate,
                                                embd::String string) {
  StringResource8* string_resource{
      new StringResource8(isolate, std::move(string))};
  v8::Local<v8::String> new_string;
  if (!v8::String::NewExternalOneByte(isolate, string_resource)
           .ToLocal(&new_string)) {
    string_resource->Unaccount(isolate);
    delete string_resource;
    return v8::String::Empty(isolate);
  }
  return new_string;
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

}  // namespace embd
