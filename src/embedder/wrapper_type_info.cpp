#include "embedder/wrapper_type_info.h"

#include "embedder/v8_binding.h"
#include "embedder/v8_object_constructor.h"
#include "embedder/v8_per_isolate_data.h"

namespace embedder {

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
          V8String(isolate, interface_name));
      break;
    case kIdlNamespace:
      v8_template = v8::ObjectTemplate::New(isolate);
      break;
    case kIdlCallbackInterface:
      v8_template = v8::FunctionTemplate::New(
          isolate, V8ObjectConstructor::IsValidConstructorMode,
          V8String(isolate, interface_name));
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

}  // namespace embedder
