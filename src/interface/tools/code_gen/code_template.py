# ──────────────────────────────────────────────────────────────────────
# Templates — Header (V8 bridge class only)
# ──────────────────────────────────────────────────────────────────────

V8_HEADER_TEMPLATE = """\
#pragma once

#include "embedder/v8_interface_bridge.h"
#include "embedder/script_wrappable.h"
#include "embedder/wrapper_type_info.h"

namespace {namespace} {{

class {name};

class V8{name} final : public embd::V8InterfaceBridge<V8{name}, {name}> {{
 public:
  using NativeType = {name};
  static constexpr const embd::WrapperTypeInfo* GetWrapperTypeInfo() {{
    return &wrapper_type_info_;
  }}
  static constexpr v8::CppHeapPointerTag kThisTag{{
      static_cast<v8::CppHeapPointerTag>({tag})}};
  static constexpr v8::CppHeapPointerTag kMaxSubclassTag{{
      static_cast<v8::CppHeapPointerTag>({max_subclass_tag})}};
  static constexpr v8::CppHeapPointerTagRange kTagRange{{
      v8::CppHeapPointerTagRange{{kThisTag, kMaxSubclassTag}}}};

  static void InstallInterfaceTemplate(
      v8::Isolate* isolate,
      v8::Local<v8::Template> interface_template);
  static void InstallContextDependentProperties(
      v8::Isolate* isolate,
      v8::Local<v8::Context> context,
      v8::Local<v8::Object> instance_object,
      v8::Local<v8::Object> prototype_object,
      v8::Local<v8::Object> interface_object,
      v8::Local<v8::Template> interface_template);

 private:
  friend class {name};
  static const embd::WrapperTypeInfo wrapper_type_info_;
}};

std::span<const intptr_t> GetRefTableOfV8{name}();

}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# Templates — Source (V8 bridge implementation)
# ──────────────────────────────────────────────────────────────────────

V8_CPP_TEMPLATE = """\
#include "v8_{name_lower}.h"
#include "{name_lower}.h"
{dep_includes}

#include "embedder/check_argument.h"
#include "embedder/generated_code_helper.h"
#include "embedder/script_state.h"
#include "embedder/v8_throw_exception.h"

namespace {namespace} {{

const embd::WrapperTypeInfo V8{name}::wrapper_type_info_{{
    embd::kCppGCEmbedderID,
    V8{name}::InstallInterfaceTemplate,
    V8{name}::InstallContextDependentProperties,
    "{name}",
    {parent},
    V8{name}::kThisTag,
    V8{name}::kMaxSubclassTag,
    embd::WrapperTypeInfo::kWrapperTypeObjectPrototype,
    embd::WrapperTypeInfo::kObjectClassId,
    embd::WrapperTypeInfo::kNotInheritFromActiveScriptWrappable,
    embd::WrapperTypeInfo::kIdlInterface,
}};
const embd::WrapperTypeInfo& {namespace}::{name}::wrapper_type_info_{{
    V8{name}::wrapper_type_info_}};

{callbacks}
{exposed_construct_callbacks}
{install_template}
{install_context}
{ref_table}
}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# Callback templates
# ──────────────────────────────────────────────────────────────────────

ILLEGAL_CONSTRUCT = """\
void {name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  embd::V8ThrowException::ThrowTypeError(isolate, "Illegal constructor");
}}"""

# 构造函数回调
CONSTRUCT_WITH_ARGS = """\
void {name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  {check_block}
  
  v8::Isolate* isolate{{info.GetIsolate()}};
  if (!info.IsConstructCall()) {{
    embd::V8ThrowException::ThrowTypeError(isolate, "Illegal constructor");
    return;
  }}

  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {arg_convert}
  auto&& receiver{{{name}::Create({call_args})}};
  receiver->AssociateWithWrapper(isolate, v8_receiver);
}}"""

# 属性访问器函数回调
ATTR_GETTER = """\
void {name}{PascalProp}AttributeGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  v8::Isolate* isolate{{info.GetIsolate()}};
  {name}* receiver{{V8{name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  {arg_convert}
  auto&& return_value{{receiver->Get{PascalProp}({call_args})}};
  embd::V8SetReturnValue(info, return_value);
}}"""

# 属性设置器函数回调
ATTR_SETTER = """\
void {name}{PascalProp}AttributeSetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  {check_block}
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  v8::Isolate* isolate{{info.GetIsolate()}};
  {name}* receiver{{V8{name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  {arg_convert}
  receiver->Set{PascalProp}({call_args});
}}"""

# 一般函数回调
OPERATION = """\
void {name}{PascalProp}OperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  {check_block}
  v8::Isolate* isolate{{info.GetIsolate()}};
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {name}* receiver{{V8{name}::ToWrappableUnsafe(isolate, v8_receiver)}};
{call_body}
}}"""

OPERATION_BODY_AUTO = """
{arg_convert}
{call_line}
{return_set}
"""

# 暴露在全局对象上的构造函数回调
EXPOSED_CONSTRUCT = """\
void {type_name}ExposedConstructCallback(
    v8::Local<v8::Name> property,
    const v8::PropertyCallbackInfo<v8::Value>& info) {{
  embd::V8SetReturnValue(info, embd::GetExposedInterfaceObject(
      info.GetIsolate(), info.HolderV2(), V8{type_name}::GetWrapperTypeInfo()));
}}"""

# ──────────────────────────────────────────────────────────────────────
# InstallInterfaceTemplate
# ──────────────────────────────────────────────────────────────────────
PARENT_EMPTY_TEMPLATE = """\
  v8::Local<v8::FunctionTemplate> parent_interface_template;"""
PARENT_TEMPLATE = """\
  v8::Local<v8::FunctionTemplate> parent_interface_template =
      wrapper_type_info->parent_class->GetV8ClassTemplate(isolate)
          .As<v8::FunctionTemplate>();"""

INSTALL_TEMPLATE = """\
void V8{name}::InstallInterfaceTemplate(
    v8::Isolate* isolate,
    v8::Local<v8::Template> interface_template) {{
  const embd::WrapperTypeInfo* wrapper_type_info{{
      V8{name}::GetWrapperTypeInfo()}};
  v8::Local interface_function_template{{
      interface_template.As<v8::FunctionTemplate>()}};
  v8::Local instance_object_template{{
      interface_function_template->InstanceTemplate()}};
  v8::Local prototype_object_template{{
      interface_function_template->PrototypeTemplate()}};
  {parent_template}
  embd::SetupIDLInterfaceTemplate(
      isolate, wrapper_type_info, instance_object_template,
      prototype_object_template, interface_function_template,
      parent_interface_template);

  instance_object_template->SetImmutableProto();
  prototype_object_template->SetImmutableProto();

  {ctor_setup}
  {signature}
  {install_attrs}
  {install_ops}
  {install_exposed}
}}"""

INSTALL_CONTEXT = """\
void V8{name}::InstallContextDependentProperties(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Object> instance_object,
    v8::Local<v8::Object> prototype_object,
    v8::Local<v8::Object> interface_object,
    v8::Local<v8::Template> interface_template) {{
  const embd::WrapperTypeInfo* wrapper_type_info{{
      V8{name}::GetWrapperTypeInfo()}};
  v8::Local interface_function_template{{
      interface_template.As<v8::FunctionTemplate>()}};
  v8::Local instance_object_template{{
      interface_function_template->InstanceTemplate()}};
  v8::Local prototype_object_template{{
      interface_function_template->PrototypeTemplate()}};
  {parent_template}

  {install_body}
}}"""

REF_TABLE = """\
std::span<const intptr_t> GetRefTableOfV8{name}() {{
  static const intptr_t kReferenceTable[]{{
{table_body}
  }};
  return kReferenceTable;
}}
"""