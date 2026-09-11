#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""C++ code templates for the IDL tool chain.

Counterpart of json_gen_cpp/code_template.py.  The shared templates
(V8_HEADER_TEMPLATE, CPP_HEADER, INSTALL_TEMPLATE, ...) are re-exported from
json_gen_cpp/code_template.py -- loaded under a private module name so both
tool chains keep a single template source without a sys.path collision --
and the Web IDL specific templates (enum / typedef / overload dispatch) are
defined here.
"""
# ──────────────────────────────────────────────────────────────────────
# Web IDL specific templates
# ──────────────────────────────────────────────────────────────────────

V8_HEADER_TEMPLATE = """\
#pragma once

#include "embedder/v8_interface_bridge.h"
#include "embedder/wrapper_type_info.h"

namespace {namespace} {{

class {class_name};

class V8{class_name} final : public embd::V8InterfaceBridge<V8{class_name}, {class_name}> {{
 public:
  static constexpr const embd::WrapperTypeInfo* GetWrapperTypeInfo() {{
    return &wrapper_type_info_;
  }}

#if V8_AT_LEAST(13, 0, 0)
  static constexpr v8::CppHeapPointerTag kThisTag{{
      static_cast<v8::CppHeapPointerTag>({tag})}};
  static constexpr v8::CppHeapPointerTag kMaxSubclassTag{{
      static_cast<v8::CppHeapPointerTag>({max_subclass_tag})}};
  static constexpr v8::CppHeapPointerTagRange kTagRange{{
      v8::CppHeapPointerTagRange{{kThisTag, kMaxSubclassTag}}}};
#endif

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

{handler_callbacks}

 private:
  friend class {class_name};
  static const embd::WrapperTypeInfo wrapper_type_info_;
}};

std::span<const intptr_t> GetRefTableOfV8{class_name}();

}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# Templates — Source (V8 bridge implementation)
# ──────────────────────────────────────────────────────────────────────

V8_CPP_TEMPLATE = """\
{dep_includes}

#include "embedder/check_argument.h"
#include "embedder/exception_state.h"
#include "embedder/generated_code_helper.h"
#include "embedder/script_state.h"
#include "embedder/script_value.h"
#include "embedder/v8_get_set_value.h"
#include "embedder/v8_traits.h"

namespace {namespace} {{

const embd::WrapperTypeInfo V8{class_name}::wrapper_type_info_{{
    embd::kCppGCEmbedderID,
    V8{class_name}::InstallInterfaceTemplate,
    V8{class_name}::InstallContextDependentProperties,
    "{interface_name}",
    {parent_wrapper},
#if V8_AT_LEAST(13, 0, 0)
    V8{class_name}::kThisTag,
    V8{class_name}::kMaxSubclassTag,
    V8{class_name}::kTagRange,
#endif
    embd::WrapperTypeInfo::kWrapperTypeObjectPrototype,
    embd::WrapperTypeInfo::kObjectClassId,
    embd::WrapperTypeInfo::kNotInheritFromActiveScriptWrappable,
    embd::WrapperTypeInfo::kIdlInterface,
}};
const embd::WrapperTypeInfo& {namespace}::{class_name}::wrapper_type_info_{{
    V8{class_name}::wrapper_type_info_}};

{callbacks}
{install_template}
{install_context}
{ref_table}
}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# Callback templates
# ──────────────────────────────────────────────────────────────────────

ILLEGAL_CONSTRUCT = """\
void {class_name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  embd::V8ThrowException::ThrowTypeError(isolate, "Illegal constructor");
}}
"""

# 构造函数回调
CONSTRUCT_WITH_ARGS = """\
void {class_name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  if (!info.IsConstructCall()) {{
    embd::V8ThrowException::ThrowTypeError(isolate, "Illegal constructor");
    return;
  }}

  {check_block}

  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {call_block}
}}
"""

# 属性访问器函数回调
ATTR_GETTER = """\
void {class_name}{PascalProp}AttributeGetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  {call_block}
}}
"""

# 属性设置器函数回调
ATTR_SETTER = """\
void {class_name}{PascalProp}AttributeSetterCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  {check_block}
  v8::Isolate* isolate{{info.GetIsolate()}};
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  {call_block}
}}
"""

# 一般函数回调
OPERATION = """\
void {class_name}{PascalProp}OperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  {check_block}
  v8::Isolate* isolate{{info.GetIsolate()}};
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
{call_block}
}}
"""

NAMED_GETTER_CALLBACK = """
v8::Intercepted V8{class_name}::NamedPropertyGetterCallback(
    v8::Local<v8::Name> v8_property_name,
    const v8::PropertyCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  embd::String property{{embd::V8GetArgValue<embd::String>(info, v8_property_name)}};
  {call_block}
}}
"""
INDEXED_GETTER_CALLBACK = """
v8::Intercepted V8{class_name}::IndexedPropertyGetterCallback(
    uint32_t property, const v8::PropertyCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}
}}
"""

NAMED_SETTER_CALLBACK = """
v8::Intercepted V8{class_name}::NamedPropertySetterCallback(v8::Local<v8::Name> v8_property_name, v8::Local<v8::Value> v8_property_value, const v8::PropertyCallbackInfo<void>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""
INDEXED_SETTER_CALLBACK = """
v8::Intercepted V8{class_name}::IndexedPropertySetterCallback(uint32_t property, v8::Local<v8::Value> v8_property_value, const v8::PropertyCallbackInfo<void>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""

NAMED_DELETER_CALLBACK = """
v8::Intercepted V8{class_name}::NamedPropertyDeleterCallback(
    v8::Local<v8::Name> v8_property_name,
    const v8::PropertyCallbackInfo<v8::Boolean>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""
INDEXED_DELETER_CALLBACK = """
v8::Intercepted V8{class_name}::IndexedPropertyDeleterCallback(
    uint32_t property, const v8::PropertyCallbackInfo<v8::Boolean>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""

NAMED_QUERY_CALLBACK = """
v8::Intercepted V8{class_name}::NamedPropertyQueryCallback(
    v8::Local<v8::Name> v8_property_name,
    const v8::PropertyCallbackInfo<v8::Integer>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""
INDEXED_QUERY_CALLBACK = """
v8::Intercepted V8{class_name}::IndexedPropertyQueryCallback(
    uint32_t property, const v8::PropertyCallbackInfo<v8::Integer>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""

NAMED_ENUMERATOR_CALLBACK = """
void V8{class_name}::NamedPropertyEnumeratorCallback(
    const v8::PropertyCallbackInfo<v8::Array>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};

  {call_block}
}}
"""
INDEXED_ENUMERATOR_CALLBACK = """
void V8{class_name}::IndexedPropertyEnumeratorCallback(
    const v8::PropertyCallbackInfo<v8::Array>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};

  {call_block}
}}
"""

NAMED_DEFINER_CALLBACK = """
v8::Intercepted V8{class_name}::NamedPropertyDefinerCallback(
    v8::Local<v8::Name> v8_property_name,
    const v8::PropertyDescriptor& v8_property_desc,
    const v8::PropertyCallbackInfo<void>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""
INDEXED_DEFINER_CALLBACK = """
v8::Intercepted V8{class_name}::IndexedPropertyDefinerCallback(
    uint32_t property,
    const v8::PropertyDescriptor& v8_property_desc,
    const v8::PropertyCallbackInfo<void>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
  if (!receiver) {{ return v8::Intercepted::kNo; }}

  {call_block}

  return v8::Intercepted::kNo;
}}
"""

NAMED_DESCRIPTOR_CALLBACK = """
v8::Intercepted V8{class_name}::NamedPropertyDescriptorCallback(
    v8::Local<v8::Name> v8_property_name,
    const v8::PropertyCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};
  
  {call_block}

  return v8::Intercepted::kNo;
}}
"""
INDEXED_DESCRIPTOR_CALLBACK = """
v8::Intercepted V8{class_name}::IndexedPropertyDescriptorCallback(
    uint32_t property,
    const v8::PropertyCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  v8::Local<v8::Object> v8_receiver{{info.Holder()}};

  {call_block}

  return v8::Intercepted::kNo;
}}
"""

# 暴露在全局对象上的构造函数回调
EXPOSED_CONSTRUCT = """\
void {type_name}ExposedConstructCallback(
    v8::Local<v8::Name> property,
    const v8::PropertyCallbackInfo<v8::Value>& info) {{
  embd::V8SetReturnValue(info, V8{type_name}::GetWrapperTypeInfo(),
      embd::V8ReturnValue::InterfaceObject::kInterfaceObject);
}}
"""

# ──────────────────────────────────────────────────────────────────────
# InstallInterfaceTemplate
# ──────────────────────────────────────────────────────────────────────
PARENT_EMPTY_TEMPLATE = """\
  v8::Local<v8::FunctionTemplate> parent_interface_template;"""
PARENT_TEMPLATE = """\
  v8::Local<v8::FunctionTemplate> parent_interface_template =
      wrapper_type_info->parent_class->GetV8ClassTemplate(isolate)
          .As<v8::FunctionTemplate>();"""

NAMED_HANDLER_TEMPLATE = """
instance_object_template->SetHandler(
v8::NamedPropertyHandlerConfiguration(
{callbacks}
v8::Local<v8::Value>(),
{flags}));
"""
INDEXED_HANDLER_TEMPLATE = """
instance_object_template->SetHandler(
v8::IndexedPropertyHandlerConfiguration(
{callbacks}
v8::Local<v8::Value>(),
{flags}));
"""

INSTALL_TEMPLATE = """\
void V8{class_name}::InstallInterfaceTemplate(
    v8::Isolate* isolate,
    v8::Local<v8::Template> interface_template) {{
  const embd::WrapperTypeInfo* wrapper_type_info{{
      V8{class_name}::GetWrapperTypeInfo()}};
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
  {ctor_setup}
  instance_object_template->SetImmutableProto();
  prototype_object_template->SetImmutableProto();
  

  {named_handler}
  {indexed_handler}
  
  {signature}
  {install_constants}
  {install_attrs}
  {install_ops}
  {install_exposed}
}}"""

INSTALL_CONTEXT = """\
void V8{class_name}::InstallContextDependentProperties(
    v8::Isolate* isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Object> instance_object,
    v8::Local<v8::Object> prototype_object,
    v8::Local<v8::Object> interface_object,
    v8::Local<v8::Template> interface_template) {{
  const embd::WrapperTypeInfo* wrapper_type_info{{
      V8{class_name}::GetWrapperTypeInfo()}};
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
std::span<const intptr_t> GetRefTableOfV8{class_name}() {{
  static const intptr_t kReferenceTable[]{{
{table_body}
  }};
  return kReferenceTable;
}}
"""

DICTIONARY_DATA_HEADER = """\
#pragma once

#include "base/config.h"
#include "embedder/dictionary_base.h"
{deps_headers}

namespace {namespace} {{

{declaration_class}

class BASE_EXPORT {class_name} final : public embd::DictionaryBase {{
 public:
{properties}

 public:
  {class_name}() = default;
  static {class_name}* Create(embd::ScriptState* script_state,
                                v8::Local<v8::Value> value);

  void Trace(cppgc::Visitor*) const override;

 protected:
  const void* TemplateKey() const override;
  void FillTemplateProperties(
      std::vector<std::string_view>& properties) const override;
  v8::Local<v8::Object> FillValues(
      embd::ScriptState* script_state,
      v8::Local<v8::DictionaryTemplate> dict_template) const override;
}};

}}  // namespace {namespace}

"""

DICTIONARY_DATA_CPP = """\
#include "{low_class_name}.h"

#include "embedder/v8_traits.h"
#include "embedder/v8_get_set_value.h"
{deps_headers}

namespace {namespace} {{

{class_name}* {class_name}::Create(embd::ScriptState* script_state,
                              v8::Local<v8::Value> value) {{
  {class_name}* result{{embd::MakeThreadCppgcObject<{class_name}>()}};
  v8::Isolate* isolate{{script_state->GetIsolate()}};
  v8::Local<v8::Object> target{{value.As<v8::Object>()}};
  v8::Local<v8::Context> context{{script_state->GetContext()}};
{init_properties}
  return result;
}}

const void* {class_name}::TemplateKey() const {{
  static const void* s_key = &s_key;
  return s_key;
}}

void {class_name}::FillTemplateProperties(
    std::vector<std::string_view>& properties) const {{
  properties.assign({{{fill_properties}}});
}}

v8::Local<v8::Object> {class_name}::FillValues(
    embd::ScriptState* script_state,
    v8::Local<v8::DictionaryTemplate> dict_template) const {{
  v8::MaybeLocal<v8::Value> values[]{{
{fill_values}
  }};
  return dict_template->NewInstance(script_state->GetContext(), values);
}}

void {class_name}::Trace(cppgc::Visitor* visitor) const  {{
{visitor_properties}
}}

}}  // namespace {namespace}

"""

CPP_HEADER = """\
#pragma once

#include "base/config.h"
{deps_headers}

namespace {namespace} {{

{declaration_class}

class BASE_EXPORT {class_name} : public {parent_class_name} {{
  DEFINE_WRAPPERTYPEINFO();

 public:
  {class_name}() = default;
  ~{class_name}() override = default;

  {functions}
  
  void Trace(cppgc::Visitor* visitor) const override;
}};

}}  // namespace {namespace}

"""

CPP_SOURCE = """\
{deps_headers}

namespace {namespace} {{

{functions}
  
void {class_name}::Trace(cppgc::Visitor* visitor) const {{
  {parent_class_name}::Trace(visitor);
}}

}}  // namespace {namespace}

"""

ENUM_HEADER = """\
#pragma once

#include <cstdint>

namespace {namespace} {{

enum class {class_name} : uint8_t {{
{items}}};

}}  // namespace {namespace}
"""

TYPEDEF_HEADER = """\
#pragma once

namespace {namespace} {{

using {class_name} = {cpp_type};

}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# IDL union classes (v8_union_{members}.h / v8_union_{members}.cpp)
#
# A Web IDL union typedef (`typedef (Request or USVString) HeadersInit;`)
# generates one union class per distinct union type, mirroring Chromium's
# bind_gen/union.py: the class holds exactly one member value and provides the
# Web IDL union conversion (Create/Check), per-member accessors and the
# typedef aliases (`using HeadersInit = V8UnionRequestOrUSVString;`).
# ──────────────────────────────────────────────────────────────────────

UNION_HEADER = """\
#pragma once

#include "base/check.h"
#include "base/config.h"
#include "embedder/union_base.h"
{deps_headers}

namespace embd {{
class ScriptState;
}}  // namespace embd

namespace {namespace} {{

{declaration_class}

// IDL union type {idl_name}.
// Holds exactly one value whose type is one of the member types below.
class BASE_EXPORT {class_name} final : public embd::UnionBase {{
 public:
  // The type of the content value of this IDL union.
  enum class ContentType {{ {content_types} }};

  // Name of the union type in IDL, used in TypeError messages.
  static constexpr const char* UnionNameInIDL() {{
    return "{idl_name}";
  }}

  // Converts v8_value following the Web IDL union conversion algorithm
  // (https://webidl.spec.whatwg.org/#es-union): returns nullptr and throws a
  // TypeError when no member type matches v8_value.
  static {class_name}* Create(
      v8::Isolate* isolate, v8::Local<v8::Value> v8_value,
      embd::ExceptionState& exception_state);
  // Same conversion without an ExceptionState; the caller must have verified
  // v8_value with Check() beforehand.
  static {class_name}* Create(
      v8::Isolate* isolate, v8::Local<v8::Value> v8_value);
  // True when one of the member types accepts v8_value (embd::ArgItem uses
  // this to check arguments of this union type).
  static bool Check(v8::Isolate* isolate, v8::Local<v8::Value> v8_value);

{constructors}

  // Returns the type of the content value.
  ContentType GetContentType() const {{ return content_type_; }}

{accessors}

  // Converts the content value back into a JS value.
  v8::Local<v8::Value> ToV8(embd::ScriptState* script_state) const;

  void Trace(cppgc::Visitor* visitor) const override;

 private:
  void Clear();

  ContentType content_type_;

{member_vars}
}};

{typedef_aliases}

}}  // namespace {namespace}
"""

UNION_CPP = """\
#include "{file_base}.h"

#include "embedder/exception_state.h"
#include "embedder/script_state.h"
#include "embedder/script_wrappable.h"
#include "embedder/v8_get_set_value.h"
#include "embedder/v8_traits.h"
{deps_headers}

namespace {namespace} {{

{class_name}* {class_name}::Create(
    v8::Isolate* isolate, v8::Local<v8::Value> v8_value) {{
{create_body}
}}

{class_name}* {class_name}::Create(
    v8::Isolate* isolate, v8::Local<v8::Value> v8_value,
    embd::ExceptionState& exception_state) {{
  if (!Check(isolate, v8_value)) {{
    ThrowTypeErrorNotOfType(exception_state, UnionNameInIDL());
    return nullptr;
  }}
  return Create(isolate, v8_value);
}}

{check_def}

{constructor_defs}

{accessor_defs}

v8::Local<v8::Value> {class_name}::ToV8(
    embd::ScriptState* script_state) const {{
  switch (content_type_) {{
{to_v8_cases}
  }}
  return v8::Null(script_state->GetIsolate());
}}

void {class_name}::Trace(cppgc::Visitor* visitor) const {{
{trace_body}
}}

void {class_name}::Clear() {{
{clear_body}
}}

}}  // namespace {namespace}
"""

# Dispatch template for overloaded constructors / same-name operations.
DISPATCH_CALLBACK = """\
void {callback_name}(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  const int arg_count{{info.Length()}};
{overloads}  embd::V8ThrowException::ThrowTypeError(
      info.GetIsolate(), "No matching overload");
}}
"""

# Per-overload callbacks (named distinctly so they never collide).
CONSTRUCT_OVERLOAD = """\
void {callback_name}(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  if (!info.IsConstructCall()) {{
    embd::V8ThrowException::ThrowTypeError(isolate, "Illegal constructor");
    return;
  }}

  {check_block}

  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {call_block}
}}
"""

OPERATION_OVERLOAD = """\
void {callback_name}(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  {check_block}
  v8::Isolate* isolate{{info.GetIsolate()}};
  const v8::Local<v8::Object> v8_receiver{{info.This()}};
  {class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};
{call_block}
}}
"""
