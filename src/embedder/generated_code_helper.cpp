#include "embedder/generated_code_helper.h"

#include "base/check.h"
#include "embedder/v8_binding.h"
#include "embedder/v8_throw_exception.h"

namespace embd {

void IllegalConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  embd::V8ThrowException::ThrowTypeError(info.GetIsolate(),
                                         "Illegal constructor");
}

void SetupIDLInterfaceTemplate(v8::Isolate* isolate,
                               const v8::Local<v8::Template> interface_template,
                               const ConstructConfig& constructor) {
  const v8::Local constructor_template{
      interface_template.As<v8::FunctionTemplate>()};
  constructor_template->SetLength(constructor.length);
  constructor_template->SetCallHandler(constructor.callback);
}

void InstallAttributes(v8::Isolate* isolate,
                       const v8::Local<v8::Template> interface_template,
                       const v8::Local<v8::Signature> signature,
                       const std::span<const AttributeConfig> attributes) {
  const v8::Local constructor_template{
      interface_template.As<v8::FunctionTemplate>()};
  const v8::Local prototype_template{constructor_template->PrototypeTemplate()};
  const v8::Local instance_template{constructor_template->InstanceTemplate()};

  for (const auto& [name, get_callback, set_callback, propertyAttribute, dep,
                    sideEffectType] : attributes) {
    v8::Local<v8::FunctionTemplate> get, set;
    if (get_callback) {
      get = v8::FunctionTemplate::New(
          isolate, get_callback, v8::Local<v8::Value>{}, signature, 0,
          v8::ConstructorBehavior::kThrow, sideEffectType);
      get->SetClassName(V8AtomicString(
          isolate, std::string{"get " + std::string{name}}.c_str()));
    }
    if (set_callback) {
      set = v8::FunctionTemplate::New(
          isolate, set_callback, v8::Local<v8::Value>{}, signature, 1,
          v8::ConstructorBehavior::kThrow, sideEffectType);
      set->SetClassName(V8AtomicString(
          isolate, std::string{"set " + std::string{name}}.c_str()));
    }
    if (dep & (1 << 1)) {
      prototype_template->SetAccessorProperty(V8AtomicString(isolate, name),
                                              get, set, propertyAttribute);
    } else if (dep & (1 << 2)) {
      instance_template->SetAccessorProperty(V8AtomicString(isolate, name), get,
                                             set, propertyAttribute);
    } else if (dep & (1 << 0)) {
      constructor_template->SetAccessorProperty(V8AtomicString(isolate, name),
                                                get, set, propertyAttribute);
    }
  }
}

void InstallExposedConstructs(
    v8::Isolate* isolate,
    const v8::Local<v8::Template> interface_template,
    std::span<const ExposedConstructConfig> exposedConstructs) {
  const v8::Local constructor_template{
      interface_template.As<v8::FunctionTemplate>()};
  const v8::Local prototype_template{constructor_template->PrototypeTemplate()};
  const v8::Local instance_template{constructor_template->InstanceTemplate()};

  for (const auto& [name, callback, dep] : exposedConstructs) {
    const v8::Local property{V8AtomicString(isolate, name)};
    if (dep & (1 << 0)) {
      interface_template->SetLazyDataProperty(
          property, callback, v8::Local<v8::Value>{}, v8::DontEnum,
          v8::SideEffectType::kHasNoSideEffect);
    }
    if (dep & (1 << 1)) {
      instance_template->SetLazyDataProperty(
          property, callback, v8::Local<v8::Value>{}, v8::DontEnum,
          v8::SideEffectType::kHasNoSideEffect);
    }
    if (dep & (1 << 2)) {
      prototype_template->SetLazyDataProperty(
          property, callback, v8::Local<v8::Value>{}, v8::DontEnum,
          v8::SideEffectType::kHasNoSideEffect);
    }
  }
}

void ObjectAddFunction(const v8::Local<v8::Object> target,
                       const char* name,
                       const int length,
                       const v8::FunctionCallback callback) {
  v8::Isolate* isolate{v8::Isolate::GetCurrent()};
  const v8::Local context{isolate->GetCurrentContext()};
  const v8::Local function_template{v8::FunctionTemplate::New(
      isolate, callback, v8::Local<v8::Value>{}, v8::Local<v8::Signature>(),
      length, v8::ConstructorBehavior::kThrow)};
  function_template->SetClassName(V8AtomicString(isolate, name));
  target->Set(context, V8AtomicString(isolate, name),
              function_template->GetFunction(context).ToLocalChecked());
}

void InstallStaticAttributes(
    v8::Isolate* isolate,
    const v8::Local<v8::Template> interface_template,
    v8::Local<v8::Signature> signature,
    const std::span<const StaticAttributeConfig> attributes) {
  const v8::Local constructor_template{
      interface_template.As<v8::FunctionTemplate>()};
  const v8::Local prototype_template{constructor_template->PrototypeTemplate()};
  const v8::Local instance_template{constructor_template->InstanceTemplate()};

  for (const auto& [name, value, propertyAttribute, dep] : attributes) {
    if (dep & (1 << 0)) {
      constructor_template->Set(V8AtomicString(isolate, name),
                                v8::Integer::New(isolate, value),
                                propertyAttribute);
    }
    if (dep & (1 << 1)) {
      prototype_template->Set(V8AtomicString(isolate, name),
                              v8::Integer::New(isolate, value),
                              propertyAttribute);
    }
    if (dep & (1 << 2)) {
      instance_template->Set(V8AtomicString(isolate, name),
                             v8::Integer::New(isolate, value),
                             propertyAttribute);
    }
  }
}

void InstallOperations(v8::Isolate* isolate,
                       const v8::Local<v8::Template> interface_template,
                       const v8::Local<v8::Signature> signature,
                       const std::span<const OperationConfig> operations) {
  const v8::Local constructor_template{
      interface_template.As<v8::FunctionTemplate>()};
  const v8::Local prototype_template{constructor_template->PrototypeTemplate()};
  const v8::Local instance_template{constructor_template->InstanceTemplate()};

  for (const auto& [name, length, callback, propertyAttribute, dep,
                    sideEffectType] : operations) {
    const v8::Local function_template{v8::FunctionTemplate::New(
        isolate, callback, {}, signature, length,
        v8::ConstructorBehavior::kThrow, sideEffectType)};
    function_template->SetClassName(V8AtomicString(isolate, name));
    if (dep & (1 << 0)) {
      interface_template->Set(isolate, name, function_template,
                              propertyAttribute);
    }
    if (dep & (1 << 1)) {
      prototype_template->Set(isolate, name, function_template,
                              propertyAttribute);
    }
    if (dep & (1 << 2)) {
      instance_template->Set(isolate, name, function_template,
                             propertyAttribute);
    }
  }
}

void SetupIDLInterfaceTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> instance_template,
    v8::Local<v8::ObjectTemplate> prototype_template,
    v8::Local<v8::FunctionTemplate> interface_template,
    v8::Local<v8::FunctionTemplate> parent_interface_template) {
  v8::Local<v8::String> class_string =
      V8AtomicString(isolate, wrapper_type_info->interface_name);

  if (!parent_interface_template.IsEmpty()) {
    interface_template->Inherit(parent_interface_template);
  }
  interface_template->ReadOnlyPrototype();
  interface_template->SetClassName(class_string);
  interface_template->SetCallHandler(IllegalConstructCallback);

  prototype_template->Set(
      v8::Symbol::GetToStringTag(isolate), class_string,
      static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));

  instance_template->SetInternalFieldCount(kV8DefaultWrapperInternalFieldCount);
}

void SetupIDLNamespaceTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> interface_template) {
  v8::Local<v8::String> class_string =
      V8AtomicString(isolate, wrapper_type_info->interface_name);

  interface_template->Set(
      v8::Symbol::GetToStringTag(isolate), class_string,
      static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));
}

void SetupIDLCallbackInterfaceTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::FunctionTemplate> interface_template) {
  interface_template->RemovePrototype();
  interface_template->SetClassName(
      V8AtomicString(isolate, wrapper_type_info->interface_name));
}

void SetupIDLObservableArrayBackingListTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> instance_template,
    v8::Local<v8::FunctionTemplate> interface_template) {
  interface_template->SetClassName(
      V8AtomicString(isolate, wrapper_type_info->interface_name));

  instance_template->SetInternalFieldCount(kV8DefaultWrapperInternalFieldCount);
}

void SetupIDLSyncIteratorTemplate(
    v8::Isolate* isolate,
    const WrapperTypeInfo* wrapper_type_info,
    v8::Local<v8::ObjectTemplate> instance_template,
    v8::Local<v8::ObjectTemplate> prototype_template,
    v8::Local<v8::FunctionTemplate> interface_template,
    v8::Intrinsic parent_intrinsic_prototype,
    const char* class_string) {
  BT_DCHECK(parent_intrinsic_prototype == v8::Intrinsic::kIteratorPrototype ||
            parent_intrinsic_prototype ==
                v8::Intrinsic::kMapIteratorPrototype ||
            parent_intrinsic_prototype == v8::Intrinsic::kSetIteratorPrototype);

  v8::Local<v8::String> v8_class_string = V8String(isolate, class_string);

  // https://webidl.spec.whatwg.org/#es-iterator-prototype-object
  // https://webidl.spec.whatwg.org/#es-map-iterator
  // https://webidl.spec.whatwg.org/#es-set-iterator
  v8::Local<v8::FunctionTemplate>
      intrinsic_iterator_prototype_interface_template =
          v8::FunctionTemplate::New(isolate, nullptr, v8::Local<v8::Value>(),
                                    v8::Local<v8::Signature>(), 0,
                                    v8::ConstructorBehavior::kThrow);
  // It's not clear whether we need to remove the existing prototype object
  // before we replace it with another object. Despite that the following test
  // in V8 removes the existing one before setting a new one with a comment,
  // it's not yet crystal clear if RemovePrototype() is mandatory or not.
  // https://source.chromium.org/chromium/chromium/src/+/main:v8/test/cctest/test-api.cc;l=25249;drc=00a341994fa5cc0b41ffa0e886eeef67fce0c804
  intrinsic_iterator_prototype_interface_template->RemovePrototype();
  intrinsic_iterator_prototype_interface_template->SetIntrinsicDataProperty(
      V8AtomicString(isolate, "prototype"), parent_intrinsic_prototype);
  interface_template->Inherit(intrinsic_iterator_prototype_interface_template);

  interface_template->ReadOnlyPrototype();
  interface_template->SetClassName(v8_class_string);

  prototype_template->Set(
      v8::Symbol::GetToStringTag(isolate), v8_class_string,
      static_cast<v8::PropertyAttribute>(v8::ReadOnly | v8::DontEnum));

  instance_template->SetInternalFieldCount(kV8DefaultWrapperInternalFieldCount);
}

}  // namespace embd
