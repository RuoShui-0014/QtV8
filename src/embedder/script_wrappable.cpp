#include "embedder/script_wrappable.h"

#include "base/check.h"
#include "embedder/wrapper_type_info.h"

namespace embd {

ScriptWrappable::ScriptWrappable() = default;
ScriptWrappable::~ScriptWrappable() = default;

const char* ScriptWrappable::GetHumanReadableName() const {
  return GetWrapperTypeInfo()->interface_name;
}

v8::Local<v8::Object> ScriptWrappable::AssociateWithWrapper(
    v8::Isolate* isolate,
    const v8::Local<v8::Object> wrapper) {
  wrapper->SetAlignedPointerInInternalField(
      0, const_cast<WrapperTypeInfo*>(GetWrapperTypeInfo()));
  wrapper->SetAlignedPointerInInternalField(1, this);
#if V8_AT_LEAST(13, 0, 0)
  v8::Object::Wrap(isolate, wrapper, this, GetWrapperTypeInfo()->this_tag);
#endif
  wrapper_.Reset(isolate, wrapper);
  memory_.Reset(isolate, v8::Object::New(isolate));
  return wrapper;
}

void ScriptWrappable::UnassociateWithWrapper(v8::Isolate* isolate) {
  int indices[]{1, 0};
  void* values[]{nullptr, nullptr};
  const v8::Local wrapper{v8::Local<v8::Object>::New(isolate, wrapper_)};
  wrapper->SetAlignedPointerInInternalFields(std::size(indices), indices,
                                             values);
  wrapper_.Reset();
  memory_.Reset();
}

v8::Local<v8::Object> ScriptWrappable::ToV8(ScriptState* script_state) {
  v8::Isolate* isolate{script_state->GetIsolate()};
  if (wrapper_.IsEmpty()) {
    auto wrapper{GetWrapperTypeInfo()
                     ->GetV8InstanceTemplate(isolate)
                     ->NewInstance(isolate->GetCurrentContext())
                     .ToLocalChecked()};
    AssociateWithWrapper(isolate, wrapper);
  }
  return v8::Local<v8::Object>::New(isolate, wrapper_);
}

v8::Local<v8::Object> ScriptWrappable::ToV8(v8::Isolate* isolate) {
  if (wrapper_.IsEmpty()) {
    auto wrapper{GetWrapperTypeInfo()
                     ->GetV8InstanceTemplate(isolate)
                     ->NewInstance(isolate->GetCurrentContext())
                     .ToLocalChecked()};
    AssociateWithWrapper(isolate, wrapper);
  }
  return v8::Local<v8::Object>::New(isolate, wrapper_);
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
  auto result{memory->Set(isolate->GetCurrentContext(), property, value)};
  if (result.IsNothing()) {
    return v8::Undefined(isolate).As<v8::Value>();
  }
  return value;
}

void ScriptWrappable::ResetMemory() {
  memory_.Reset();
}

void ScriptWrappable::Trace(cppgc::Visitor* visitor) const {
  visitor->Trace(wrapper_);
  visitor->Trace(memory_);
}

}  // namespace embd
