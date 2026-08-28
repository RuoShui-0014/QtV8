#include "kitchen.h"
#include "v8_kitchen.h"

#include "embedder/check_argument.h"
#include "embedder/exception_state.h"
#include "embedder/generated_code_helper.h"
#include "embedder/script_state.h"
#include "embedder/script_value.h"
#include "embedder/v8_get_set_value.h"
#include "embedder/v8_traits.h"

namespace qtv8 {

const embd::WrapperTypeInfo V8Kitchen::wrapper_type_info_{
    embd::kCppGCEmbedderID,
    V8Kitchen::InstallInterfaceTemplate,
    V8Kitchen::InstallContextDependentProperties,
    "Kitchen",
    nullptr,
#if V8_AT_LEAST(13, 0, 0)
    V8Kitchen::kThisTag,
    V8Kitchen::kMaxSubclassTag,
    V8Kitchen::kTagRange,
#endif
    embd::WrapperTypeInfo::kWrapperTypeObjectPrototype,
    embd::WrapperTypeInfo::kObjectClassId,
    embd::WrapperTypeInfo::kNotInheritFromActiveScriptWrappable,
    embd::WrapperTypeInfo::kIdlInterface,
};
const embd::WrapperTypeInfo& qtv8::Kitchen::wrapper_type_info_{
    V8Kitchen::wrapper_type_info_};

void KitchenOwnerAttributeGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};
  auto&& return_value{receiver->GetOwner(script_state)};
  embd::V8SetReturnValue(info, return_value);
}

void KitchenOwnerAttributeSetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::String>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};
  auto&& set_value{embd::V8GetArgValue<embd::String>(info, info[0])};
  receiver->SetOwner(script_state, set_value);
}

void KitchenTotalCookedAttributeGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  
  auto&& return_value{receiver->GetTotalCooked()};
  embd::V8SetReturnValue(info, return_value);
}

void KitchenCookOperation0Callback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::String>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  auto&& arg_0{embd::V8GetArgValue<embd::String>(info, info[0])};
  if (info.Length() <= 1) {
  receiver->Cook(arg_0);
  return;
  }
  if (!embd::CheckOptionArg<1, embd::ArgItem<int32_t>>(info)) { return; }
  auto&& arg_1{embd::V8GetArgValue<int32_t>(info, info[1])};
  if (info.Length() == 2) {
  receiver->Cook(arg_0, arg_1);
  return;
  }
}

void KitchenCookOperation1Callback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  if (info.Length() <= 0) {
  receiver->Cook();
  return;
  }
  if (info.Length() > 0) {
  auto&& variadic_value{embd::V8GetVariadicArgValue(info, 0)};
  receiver->Cook(variadic_value);
  }
}

void KitchenCookOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  const int arg_count{info.Length()};
  if (arg_count >= 1 && arg_count <= 2) { KitchenCookOperation0Callback(info); return; }
  if (arg_count >= 0) { KitchenCookOperation1Callback(info); return; }
  embd::V8ThrowException::ThrowTypeError(
      info.GetIsolate(), "No matching overload");
}

void KitchenStaticCreateSharedOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  auto&& result{Kitchen::StaticCreateShared()};
  embd::V8SetReturnValue(info, result);
}

void KitchenFetchRecipeOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::String>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  auto&& arg_0{embd::V8GetArgValue<embd::String>(info, info[0])};
  auto&& result{receiver->FetchRecipe(arg_0)};
  embd::V8SetReturnValue(info, result);
}

void KitchenGetIngredientsOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Kitchen* receiver{V8Kitchen::ToWrappableUnsafe(isolate, v8_receiver)};
  if (info.Length() <= 0) {
  auto&& result{receiver->GetIngredients()};
  embd::V8SetReturnValue(info, result);
  return;
  }
  if (!embd::CheckOptionArg<0, embd::ArgItem<bool>>(info)) { return; }
  auto&& arg_0{embd::V8GetArgValue<bool>(info, info[0])};
  if (info.Length() == 1) {
  auto&& result{receiver->GetIngredients(arg_0)};
  embd::V8SetReturnValue(info, result);
  return;
  }
}
void V8Kitchen::InstallInterfaceTemplate(
    v8::Isolate* isolate,
    v8::Local<v8::Template> interface_template) {
  const embd::WrapperTypeInfo* wrapper_type_info{
      V8Kitchen::GetWrapperTypeInfo()};
  v8::Local interface_function_template{
      interface_template.As<v8::FunctionTemplate>()};
  v8::Local instance_object_template{
      interface_function_template->InstanceTemplate()};
  v8::Local prototype_object_template{
      interface_function_template->PrototypeTemplate()};
    v8::Local<v8::FunctionTemplate> parent_interface_template;
  embd::SetupIDLInterfaceTemplate(
      isolate, wrapper_type_info, instance_object_template,
      prototype_object_template, interface_function_template,
      parent_interface_template);
    interface_function_template->SetCallHandler(KitchenConstructCallback);
  interface_function_template->SetLength(1);
  instance_object_template->SetImmutableProto();
  prototype_object_template->SetImmutableProto();
  

  
  
  
  const v8::Local<v8::Signature> signature{v8::Local<v8::Signature>::Cast(interface_template)};
  
  constexpr embd::AttributeConfig attrs[]{
  {"owner", KitchenOwnerAttributeGetterCallback, KitchenOwnerAttributeSetterCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"totalCooked", KitchenTotalCookedAttributeGetterCallback, nullptr,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
};
embd::InstallAttributes(isolate, interface_template, signature, attrs);
  constexpr embd::OperationConfig operas[]{
  {"cook", 1, KitchenCookOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"createShared", 0, KitchenCreateSharedOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kConstruct},
  {"fetchRecipe", 1, KitchenFetchRecipeOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"getIngredients", 0, KitchenGetIngredientsOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
};
embd::InstallOperations(isolate, interface_template, signature, operas);
  
}
void V8Kitchen::InstallContextDependentProperties(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Object> instance_object,
    v8::Local<v8::Object> prototype_object,
    v8::Local<v8::Object> interface_object,
    v8::Local<v8::Template> interface_template) {
  const embd::WrapperTypeInfo* wrapper_type_info{
      V8Kitchen::GetWrapperTypeInfo()};
  v8::Local interface_function_template{
      interface_template.As<v8::FunctionTemplate>()};
  v8::Local instance_object_template{
      interface_function_template->InstanceTemplate()};
  v8::Local prototype_object_template{
      interface_function_template->PrototypeTemplate()};
    v8::Local<v8::FunctionTemplate> parent_interface_template;

  
}
std::span<const intptr_t> GetRefTableOfV8Kitchen() {
  static const intptr_t kReferenceTable[]{
  reinterpret_cast<intptr_t>(V8Kitchen::GetWrapperTypeInfo()),
  reinterpret_cast<intptr_t>(KitchenOwnerAttributeGetterCallback),
  reinterpret_cast<intptr_t>(KitchenOwnerAttributeSetterCallback),
  reinterpret_cast<intptr_t>(KitchenTotalCookedAttributeGetterCallback),
  reinterpret_cast<intptr_t>(KitchenCookOperationCallback),
  reinterpret_cast<intptr_t>(KitchenStaticCreateSharedOperationCallback),
  reinterpret_cast<intptr_t>(KitchenFetchRecipeOperationCallback),
  reinterpret_cast<intptr_t>(KitchenGetIngredientsOperationCallback)
  };
  return kReferenceTable;
}
}  // namespace qtv8
