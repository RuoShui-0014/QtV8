#pragma once

#include <v8.h>

#include <cstdint>

#include "embedder/emb_string.h"
#include "embedder/version_macros.h"
#include "embedder/wrapper_type_info.h"
#include "v8-isolate.h"

namespace embd {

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

class StringResource16 : public v8::String::ExternalStringResource {
  v8::Isolate* isolate_{};
  embd::String16 string_;

 public:
  explicit StringResource16(v8::Isolate* isolate, embd::String16 string)
      : isolate_{isolate}, string_{string} {}
  ~StringResource16() override = default;

  const uint16_t* data() const override {
    return (const uint16_t*)string_.data();
  }

  size_t length() const override { return string_.length(); }
};

inline v8::Local<v8::String> MakeExternalString(v8::Isolate* isolate,
                                                const embd::String& string) {
  StringResource8* string_resource{
      new StringResource8(isolate, std::move(string))};
  v8::Local<v8::String> new_string;
  if (!v8::String::NewExternalOneByte(isolate, string_resource)
           .ToLocal(&new_string)) {
#if V8_AT_LEAST(13, 0, 0)
    string_resource->Unaccount(isolate);
#endif
    delete string_resource;
    return v8::String::Empty(isolate);
  }
  return new_string;
}

inline v8::Local<v8::String> MakeExternalString16(
    v8::Isolate* isolate,
    const embd::String16& string) {
  StringResource16* string_resource{
      new StringResource16(isolate, std::move(string))};
  v8::Local<v8::String> new_string;
  if (!v8::String::NewExternalTwoByte(isolate, string_resource)
           .ToLocal(&new_string)) {
#if V8_AT_LEAST(13, 0, 0)
    string_resource->Unaccount(isolate);
#endif
    delete string_resource;
    return v8::String::Empty(isolate);
  }
  return new_string;
};

inline v8::Local<v8::String> V8String(
    v8::Isolate* isolate,
    const char* string,
    const v8::NewStringType type = v8::NewStringType::kNormal) {
  if (!string) {
    return v8::String::Empty(isolate);
  }
  return v8::String::NewFromUtf8(isolate, string, type).ToLocalChecked();
}

inline v8::Local<v8::String> V8String(
    v8::Isolate* isolate,
    const embd::String& string,
    const v8::NewStringType type = v8::NewStringType::kNormal) {
  if (string.IsNull()) {
    return v8::String::Empty(isolate);
  }
  return v8::String::NewFromUtf8(isolate, string.data(), type).ToLocalChecked();
}

inline v8::Local<v8::String> V8String(
    v8::Isolate* isolate,
    const embd::String16& string,
    const v8::NewStringType type = v8::NewStringType::kNormal) {
  return v8::String::NewFromTwoByte(
             isolate, reinterpret_cast<const uint16_t*>(string.data()))
      .ToLocalChecked();
}

inline v8::Local<v8::String> V8AtomicString(v8::Isolate* isolate,
                                            const char* string) {
  if (!string) {
    return v8::String::Empty(isolate);
  }
  return v8::String::NewFromUtf8(isolate, string,
                                 v8::NewStringType::kInternalized)
      .ToLocalChecked();
}

template <typename Wrappable>
  requires(std::derived_from<Wrappable, embd::ScriptWrappable>)
v8::Local<v8::ObjectTemplate> GetPrototypeTemplate(v8::Isolate* isolate) {
  return Wrappable::GetStaticWrapperTypeInfo()->GetV8PrototypeTemplate(isolate);
}

template <typename Wrappable>
  requires(std::derived_from<Wrappable, embd::ScriptWrappable>)
v8::Local<v8::ObjectTemplate> GetInstanceTemplate(v8::Isolate* isolate) {
  return Wrappable::GetStaticWrapperTypeInfo()->GetV8InstanceTemplate(isolate);
}

template <typename Wrappable>
  requires(std::derived_from<Wrappable, embd::ScriptWrappable>)
v8::Local<v8::Function> NewFunction(v8::Isolate* isolate,
                                    const v8::Local<v8::Context> context) {
  const v8::Local<v8::FunctionTemplate> handle_template{
      Wrappable::GetStaticWrapperTypeInfo()->GetV8FunctionTemplate(isolate)};
  v8::Local<v8::Function> function;
  if (handle_template->GetFunction(context).ToLocal(&function)) {
    return function;
  }
  return {};
}

template <typename Wrappable>
  requires(std::derived_from<Wrappable, embd::ScriptWrappable>)
v8::Local<v8::Object> NewTemplateInstance(v8::Isolate* isolate,
                                          const v8::Local<v8::Context> context,
                                          Wrappable* wrappable) {
  const v8::Local<v8::FunctionTemplate> handle_template{
      Wrappable::GetStaticWrapperTypeInfo()->GetV8FunctionTemplate(isolate)};
  v8::Local<v8::Object> target{};
  if (handle_template->InstanceTemplate()->NewInstance(context).ToLocal(
          &target)) {
    wrappable->AssociateWithWrapper(isolate, target);
  }
  return target;
}

template <typename Wrappable>
  requires(std::derived_from<Wrappable, embd::ScriptWrappable>)
bool IsInstance(v8::Isolate* isolate, const v8::Local<v8::Value> target) {
  const v8::Local<v8::FunctionTemplate> handle_template{
      Wrappable::GetStaticWrapperTypeInfo()->GetV8FunctionTemplate(isolate)};
  return handle_template->HasInstance(target);
}

}  // namespace embd
