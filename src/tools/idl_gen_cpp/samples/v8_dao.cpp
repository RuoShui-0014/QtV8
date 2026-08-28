#include "dao.h"
#include "v8_dao.h"
#include "timer_callback.h"
#include "string.h"

#include "embedder/check_argument.h"
#include "embedder/exception_state.h"
#include "embedder/generated_code_helper.h"
#include "embedder/script_state.h"
#include "embedder/script_value.h"
#include "embedder/v8_get_set_value.h"
#include "embedder/v8_traits.h"

namespace qtv8 {

const embd::WrapperTypeInfo V8Dao::wrapper_type_info_{
    embd::kCppGCEmbedderID,
    V8Dao::InstallInterfaceTemplate,
    V8Dao::InstallContextDependentProperties,
    "Dao",
    nullptr,
#if V8_AT_LEAST(13, 0, 0)
    V8Dao::kThisTag,
    V8Dao::kMaxSubclassTag,
    V8Dao::kTagRange,
#endif
    embd::WrapperTypeInfo::kWrapperTypeObjectPrototype,
    embd::WrapperTypeInfo::kObjectClassId,
    embd::WrapperTypeInfo::kNotInheritFromActiveScriptWrappable,
    embd::WrapperTypeInfo::kIdlInterface,
};
const embd::WrapperTypeInfo& qtv8::Dao::wrapper_type_info_{
    V8Dao::wrapper_type_info_};

void DaoDaoAttributeGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  
  auto&& return_value{receiver->GetDao()};
  embd::V8SetReturnValue(info, return_value);
}

void DaoAtobOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::ArgItem<embd::String>>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  embd::ExceptionState exception_state{info.GetIsolate()};
  auto&& arg_0{embd::V8GetArgValue<embd::String>(info, info[0])};
  auto&& result{receiver->Atob(exception_state, arg_0)};
  if (exception_state.HadException()) { return; }
  embd::V8SetReturnValue(info, result);
}

void DaoBtoaOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::ArgItem<embd::String>>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  embd::ExceptionState exception_state{info.GetIsolate()};
  auto&& arg_0{embd::V8GetArgValue<embd::String>(info, info[0])};
  auto&& result{receiver->Btoa(exception_state, arg_0)};
  if (exception_state.HadException()) { return; }
  embd::V8SetReturnValue(info, result);
}

void DaoSetTimeoutOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::ArgItem<TimerCallback>>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};
  auto&& arg_0{embd::V8GetArgValue<TimerCallback>(info, info[0])};
  if (info.Length() <= 1) {
  auto&& result{receiver->SetTimeout(script_state, arg_0)};
  embd::V8SetReturnValue(info, result);
  return;
  }
  if (!embd::CheckOptionArg<1, embd::ArgItem<int32_t>>(info)) { return; }
  auto&& arg_1{embd::V8GetArgValue<int32_t>(info, info[1])};
  if (info.Length() == 2) {
  auto&& result{receiver->SetTimeout(script_state, arg_0, arg_1)};
  embd::V8SetReturnValue(info, result);
  return;
  }
  if (info.Length() > 2) {
  auto&& variadic_value{embd::V8GetVariadicArgValue(info, 2)};
  auto&& result{receiver->SetTimeout(script_state, arg_0, arg_1, variadic_value)};
  embd::V8SetReturnValue(info, result);
  }
}

void DaoClearTimeoutOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};
  if (info.Length() <= 0) {
  receiver->ClearTimeout(script_state);
  return;
  }
  if (!embd::CheckOptionArg<0, embd::ArgItem<int32_t>>(info)) { return; }
  auto&& arg_0{embd::V8GetArgValue<int32_t>(info, info[0])};
  if (info.Length() == 1) {
  receiver->ClearTimeout(script_state, arg_0);
  return;
  }
}

void DaoSetIntervalOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (!embd::CheckRequireArgs<embd::ArgItem<TimerCallback>>(info)) { return; }

  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};
  auto&& arg_0{embd::V8GetArgValue<TimerCallback>(info, info[0])};
  if (info.Length() <= 1) {
  auto&& result{receiver->SetInterval(script_state, arg_0)};
  embd::V8SetReturnValue(info, result);
  return;
  }
  if (!embd::CheckOptionArg<1, embd::ArgItem<int32_t>>(info)) { return; }
  auto&& arg_1{embd::V8GetArgValue<int32_t>(info, info[1])};
  if (info.Length() == 2) {
  auto&& result{receiver->SetInterval(script_state, arg_0, arg_1)};
  embd::V8SetReturnValue(info, result);
  return;
  }
  if (info.Length() > 2) {
  auto&& variadic_value{embd::V8GetVariadicArgValue(info, 2)};
  auto&& result{receiver->SetInterval(script_state, arg_0, arg_1, variadic_value)};
  embd::V8SetReturnValue(info, result);
  }
}

void DaoClearIntervalOperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {
  
  v8::Isolate* isolate{info.GetIsolate()};
  const v8::Local<v8::Object> v8_receiver{info.This()};
  Dao* receiver{V8Dao::ToWrappableUnsafe(isolate, v8_receiver)};
  v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};
  embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};
  if (info.Length() <= 0) {
  receiver->ClearInterval(script_state);
  return;
  }
  if (!embd::CheckOptionArg<0, embd::ArgItem<int32_t>>(info)) { return; }
  auto&& arg_0{embd::V8GetArgValue<int32_t>(info, info[0])};
  if (info.Length() == 1) {
  receiver->ClearInterval(script_state, arg_0);
  return;
  }
}
void V8Dao::InstallInterfaceTemplate(
    v8::Isolate* isolate,
    v8::Local<v8::Template> interface_template) {
  const embd::WrapperTypeInfo* wrapper_type_info{
      V8Dao::GetWrapperTypeInfo()};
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
  
  instance_object_template->SetImmutableProto();
  prototype_object_template->SetImmutableProto();
  

  
  
  
  const v8::Local<v8::Signature> signature{v8::Local<v8::Signature>::Cast(interface_template)};
  
  constexpr embd::AttributeConfig attrs[]{
  {"dao", DaoDaoAttributeGetterCallback, nullptr,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
};
embd::InstallAttributes(isolate, interface_template, signature, attrs);
  constexpr embd::OperationConfig operas[]{
  {"atob", 1, DaoAtobOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"btoa", 1, DaoBtoaOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"setTimeout", 1, DaoSetTimeoutOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"clearTimeout", 0, DaoClearTimeoutOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"setInterval", 1, DaoSetIntervalOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
  {"clearInterval", 0, DaoClearIntervalOperationCallback,
  v8::PropertyAttribute::None, embd::Dependence::kPrototype},
};
embd::InstallOperations(isolate, interface_template, signature, operas);
  
}
void V8Dao::InstallContextDependentProperties(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Object> instance_object,
    v8::Local<v8::Object> prototype_object,
    v8::Local<v8::Object> interface_object,
    v8::Local<v8::Template> interface_template) {
  const embd::WrapperTypeInfo* wrapper_type_info{
      V8Dao::GetWrapperTypeInfo()};
  v8::Local interface_function_template{
      interface_template.As<v8::FunctionTemplate>()};
  v8::Local instance_object_template{
      interface_function_template->InstanceTemplate()};
  v8::Local prototype_object_template{
      interface_function_template->PrototypeTemplate()};
    v8::Local<v8::FunctionTemplate> parent_interface_template;

  
}
std::span<const intptr_t> GetRefTableOfV8Dao() {
  static const intptr_t kReferenceTable[]{
  reinterpret_cast<intptr_t>(V8Dao::GetWrapperTypeInfo()),
  reinterpret_cast<intptr_t>(DaoDaoAttributeGetterCallback),
  reinterpret_cast<intptr_t>(DaoAtobOperationCallback),
  reinterpret_cast<intptr_t>(DaoBtoaOperationCallback),
  reinterpret_cast<intptr_t>(DaoSetTimeoutOperationCallback),
  reinterpret_cast<intptr_t>(DaoClearTimeoutOperationCallback),
  reinterpret_cast<intptr_t>(DaoSetIntervalOperationCallback),
  reinterpret_cast<intptr_t>(DaoClearIntervalOperationCallback)
  };
  return kReferenceTable;
}
}  // namespace qtv8
