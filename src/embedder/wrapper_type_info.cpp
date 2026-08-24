#include "embedder/wrapper_type_info.h"

#include "embedder/v8_binding.h"
#include "embedder/v8_object_constructor.h"
#include "embedder/v8_per_isolate_data.h"

namespace embd {

v8::Local<v8::Template> WrapperTypeInfo::GetV8ClassTemplate(
    v8::Isolate* isolate) const {
  V8PerIsolateData* per_isolate_data{V8PerIsolateData::From(isolate)};
  v8::Local v8_template{per_isolate_data->FindV8Template(this)};
  if (!v8_template.IsEmpty()) {
    return v8_template;
  }

  switch (idl_definition_kind) {
    case kIdlInterface:
      v8_template = v8::FunctionTemplate::New(
          isolate, V8ObjectConstructor::IsValidConstructorMode,
          V8AtomicString(isolate, interface_name));
      break;
    case kIdlNamespace:
      v8_template = v8::ObjectTemplate::New(isolate);
      break;
    case kIdlCallbackInterface:
      v8_template = v8::FunctionTemplate::New(
          isolate, V8ObjectConstructor::IsValidConstructorMode,
          V8AtomicString(isolate, interface_name));
      break;
    case kIdlObservableArray:
      v8_template = v8::FunctionTemplate::New(isolate);
      break;
    case kIdlSyncIterator:
      v8_template = v8::FunctionTemplate::New(isolate);
      break;
    case kCustomWrappableKind:
      v8_template = v8::FunctionTemplate::New(isolate);
      break;
    default:;
  }
  install_interface_template_func(isolate, v8_template);
  per_isolate_data->AddV8Template(this, v8_template);
  return v8_template;
}

v8::Local<v8::FunctionTemplate> WrapperTypeInfo::GetV8FunctionTemplate(
    v8::Isolate* isolate) const {
  return GetV8ClassTemplate(isolate).As<v8::FunctionTemplate>();
}

v8::Local<v8::ObjectTemplate> WrapperTypeInfo::GetV8PrototypeTemplate(
    v8::Isolate* isolate) const {
  auto interface_template{
      GetV8ClassTemplate(isolate).As<v8::FunctionTemplate>()};
  return interface_template->PrototypeTemplate();
}

v8::Local<v8::ObjectTemplate> WrapperTypeInfo::GetV8InstanceTemplate(
    v8::Isolate* isolate) const {
  auto interface_template{
      GetV8ClassTemplate(isolate).As<v8::FunctionTemplate>()};
  return interface_template->InstanceTemplate();
}

}  // namespace embd
