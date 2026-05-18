#include "embedder/script_wrappable.h"

#include "base/check.h"
#include "embedder/wrapper_type_info.h"

namespace embedder {

ScriptWrappable::ScriptWrappable() = default;
ScriptWrappable::~ScriptWrappable() = default;

void ScriptWrappable::Wrap(v8::Isolate* isolate,
                           const v8::Local<v8::Object> object,
                           const WrapperTypeInfo* wrapper_type_info,
                           ScriptWrappable* wrappable) {
  BT_DCHECK(wrappable->wrapper_.IsEmpty());
  BT_DCHECK(object->InternalFieldCount() > 1);
  // object->SetAlignedPointerInInternalField(
  //     0, const_cast<WrapperTypeInfo*>(wrapper_type_info));
  // object->SetAlignedPointerInInternalField(1, wrappable);
  v8::Object::Wrap(isolate, object, wrappable, wrapper_type_info->this_tag);
  wrappable->wrapper_.Reset(isolate, object);
  wrappable->memory_.Reset(isolate, v8::Object::New(isolate));
}

v8::Local<v8::Object> ScriptWrappable::AssociateWithWrapper(
    v8::Isolate* isolate,
    const v8::Local<v8::Object> wrapper) {
  v8::Object::Wrap(isolate, wrapper, this, GetWrapperTypeInfo()->this_tag);
  wrapper_.Reset(isolate, wrapper);
  memory_.Reset(isolate, v8::Object::New(isolate));
  return wrapper;
}

void ScriptWrappable::UnassociateWithWrapper(v8::Isolate* isolate) {
  int indices[]{1, 0};
  void* values[]{nullptr, nullptr};
  const v8::Local wrapper{V8Object(isolate)};
  wrapper->SetAlignedPointerInInternalFields(std::size(indices), indices,
                                             values);
  wrapper_.Reset();
  memory_.Reset();
}

v8::Local<v8::Value> ScriptWrappable::GetMemory(v8::Isolate* isolate) const {
  if (memory_.IsEmpty()) {
    return v8::Undefined(isolate).As<v8::Value>();
  }

  return memory_.Get(isolate).As<v8::Value>();
}

v8::Local<v8::Value> ScriptWrappable::GetValue(
    v8::Isolate* isolate,
    const v8::Local<v8::Name> property) const {
  if (memory_.IsEmpty()) {
    return v8::Undefined(isolate).As<v8::Value>();
  }

  const v8::Local memory{memory_.Get(isolate)};
  return memory->Get(isolate->GetCurrentContext(), property).ToLocalChecked();
}

v8::Local<v8::Value> ScriptWrappable::SetValue(
    v8::Isolate* isolate,
    const v8::Local<v8::Name> property,
    const v8::Local<v8::Value> value) const {
  if (memory_.IsEmpty()) {
    return v8::Undefined(isolate).As<v8::Value>();
  }

  const v8::Local memory{memory_.Get(isolate)};
  memory->Set(isolate->GetCurrentContext(), property, value);
  return value;
}

void ScriptWrappable::ResetMemory() {
  memory_.Reset();
}

void ScriptWrappable::Trace(cppgc::Visitor* visitor) const {
  visitor->Trace(wrapper_);
  visitor->Trace(memory_);
}

}  // namespace embedder
