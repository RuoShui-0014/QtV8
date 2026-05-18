#!/usr/bin/env python3
"""
QtV8 Interface Code Generator — V8 Bridge Layer Only

Reads JSON interface definition files and generates V8 bridge class code
(V8Xxx), similar to Chromium's WebIDL → V8 binding code generation.

The ScriptWrappable class (e.g. Dao, Event) is hand-written by the user.
This generator ONLY produces the V8 bridge layer that sits between
JavaScript and the C++ class.

Generated files are named: v8_{name_lower}.h / v8_{name_lower}.cpp

Usage:
    python gen_interface.py <interface.json> [--dry-run]

Example:
    python tools/codegen/gen_interface.py src/interface/dao.json
    → generates: src/interface/v8_dao.h, src/interface/v8_dao.cpp
"""

import json
import re
import sys
import argparse
from pathlib import Path


# ──────────────────────────────────────────────────────────────────────
# Templates — Header (V8 bridge class only)
# ──────────────────────────────────────────────────────────────────────

V8_HEADER_TEMPLATE = """\
#pragma once

#include "src/embedder/v8_interface_bridge.h"
#include "src/embedder/script_wrappable.h"
#include "src/embedder/wrapper_type_info.h"
#include "src/interface/{name_lower}.h"

namespace {namespace} {{

class V8{name} final : public embedder::V8InterfaceBridge<V8{name}, {name}> {{
 public:
  static constexpr const embedder::WrapperTypeInfo* GetWrapperTypeInfo() {{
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

 private:
  friend {name};
  static const embedder::WrapperTypeInfo wrapper_type_info_;
}};

}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# Templates — Source (V8 bridge implementation)
# ──────────────────────────────────────────────────────────────────────

V8_CPP_TEMPLATE = """\
#include "{v8_include_prefix}v8_{name_lower}.h"
{dep_includes}

#include "src/embedder/check_argument.h"
#include "src/embedder/generated_code_helper.h"

namespace {namespace} {{

////////////////////////////////////////////////////////////////////////////////
// WrapperTypeInfo
////////////////////////////////////////////////////////////////////////////////
const embedder::WrapperTypeInfo V8{name}::wrapper_type_info_{{
    embedder::kEmbedderBlink,
    V8{name}::InstallInterfaceTemplate,
    "{name}",
    nullptr,
    V8{name}::kThisTag,
    V8{name}::kMaxSubclassTag,
    embedder::WrapperTypeInfo::kWrapperTypeObjectPrototype,
    embedder::WrapperTypeInfo::kObjectClassId,
    embedder::WrapperTypeInfo::kNotInheritFromActiveScriptWrappable,
    embedder::WrapperTypeInfo::kIdlInterface,
}};
const embedder::WrapperTypeInfo& {name}::wrapper_type_info_{{
    V8{name}::wrapper_type_info_}};

{callbacks}
{exposed_construct_callbacks}
{install_template}
}}  // namespace {namespace}
"""

# ──────────────────────────────────────────────────────────────────────
# Callback templates
# ──────────────────────────────────────────────────────────────────────

ILLEGAL_CONSTRUCT = """\
void {name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  info.GetIsolate()->ThrowException(v8::Exception::TypeError(
      embedder::V8AtomicString(info.GetIsolate(), "Illegal constructor")));
}}"""

CONSTRUCT_WITH_ARGS = """\
void {name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  v8::Isolate* isolate{{info.GetIsolate()}};
  if (!embedder::CheckRequireArgs<{check_args}>(info)) {{
    return;
  }}

  if (info.IsConstructCall()) {{
{ctor_arg_convert}\
    {name}* receiver{{embedder::MakeCppgcObject<{name}>(isolate{ctor_call_args})}};
    receiver->AssociateWithWrapper(isolate, info.This());
  }}
}}"""

CUSTOM_CONSTRUCT = """\
// CUSTOM constructor — hand-written implementation in {name_lower}.cpp
// void {name}ConstructCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{ ... }}
"""

ATTR_GETTER = """\
void {name}{PascalProp}AttributeGetCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  const v8::Local v8_receiver{{info.This()}};
  {name}* blink_receiver{{V8{name}::ToWrappableUnsafe(info.GetIsolate(), v8_receiver)}};
  {return_type}{ptr_suffix} return_value{{blink_receiver->Get{PascalProp}()}};
  embedder::V8SetReturnValue(info, return_value);
}}"""

ATTR_SETTER = """\
void {name}{PascalProp}AttributeSetCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
  const v8::Local v8_receiver{{info.This()}};
  {name}* blink_receiver{{V8{name}::ToWrappableUnsafe(info.GetIsolate(), v8_receiver)}};
  {return_type} cpp_value{{embedder::V8SetReturnValue<{return_type}>(info.GetIsolate(), info[0])}};
  blink_receiver->Set{PascalProp}(cpp_value);
}}"""

# For operations: always generate CheckRequireArgs first.
# If custom=true, the body is a TODO stub — user fills in the logic.
OPERATION = """\
void {name}{PascalProp}OperationCallback(const v8::FunctionCallbackInfo<v8::Value>& info) {{
{check_block}
  v8::Isolate* isolate{{info.GetIsolate()}};
  const v8::Local v8_receiver{{info.This()}};
  {name}* blink_receiver{{V8{name}::ToWrappableUnsafe(isolate, v8_receiver)}};
{custom_body}
}}"""

OPERATION_BODY_AUTO = """
{arg_convert}
{call_line}
{return_set}
"""

OPERATION_BODY_CUSTOM = """\
  // CUSTOM: implement operation "{prop_name}" for {name}
"""

EXPOSED_CONSTRUCT = """\
void {type_name}ExposedConstructCallback(
    v8::Local<v8::Name> property,
    const v8::PropertyCallbackInfo<v8::Value>& info) {{
  info.GetReturnValue().Set(embedder::GetExposedInterfaceObject(
      info.GetIsolate(), info.HolderV2(), V8{type_name}::GetWrapperTypeInfo()));
}}"""

# ──────────────────────────────────────────────────────────────────────
# InstallInterfaceTemplate
# ──────────────────────────────────────────────────────────────────────

INSTALL_TEMPLATE = """\
void V8{name}::InstallInterfaceTemplate(
    v8::Isolate* isolate,
    v8::Local<v8::Template> interface_template) {{
  const embedder::WrapperTypeInfo* wrapper_type_info{{
      V8{name}::GetWrapperTypeInfo()}};
  v8::Local interface_function_template{{
      interface_template.As<v8::FunctionTemplate>()}};
  v8::Local instance_object_template{{
      interface_function_template->InstanceTemplate()}};
  v8::Local prototype_object_template{{
      interface_function_template->PrototypeTemplate()}};

  v8::Local<v8::FunctionTemplate> parent_interface_template;
  embedder::SetupIDLInterfaceTemplate(
      isolate, wrapper_type_info, instance_object_template,
      prototype_object_template, interface_function_template,
      parent_interface_template);

  instance_object_template->SetImmutableProto();
  prototype_object_template->SetImmutableProto();

{ctor_setup}
  const v8::Local signature{{v8::Local<v8::Signature>::Cast(interface_template)}};
{install_attrs}
{install_ops}
{install_exposed}
}}"""


# ──────────────────────────────────────────────────────────────────────
# Utility helpers
# ──────────────────────────────────────────────────────────────────────

def to_pascal_case(s: str) -> str:
    if not s:
        return s
    return s[0].upper() + s[1:]


def to_snake_case(s: str) -> str:
    result = []
    for i, ch in enumerate(s):
        if ch.isupper():
            if i > 0:
                result.append('_')
            result.append(ch.lower())
        else:
            result.append(ch)
    return ''.join(result)


def _cleanup_spacing(text: str) -> str:
    return re.sub(r'\n{3,}', '\n\n', text)


# ──────────────────────────────────────────────────────────────────────
# V8 → C++ type mapping for auto-generated operation bodies
# ──────────────────────────────────────────────────────────────────────
# Each entry: (cpp_type, conversion_template)
#   cpp_type           — C++ type used as function parameter
#   conversion_template — generates code to extract the C++ value from info[i]
#                         uses {var} for variable name, {isolate} for isolate var, {i} for arg index

V8_TO_CPP = {
    "v8::String": (
        "std::string_view",
        "  v8::String::Utf8Value {var}{{{isolate}, info[{i}]}};",
    ),
    "v8::Number": (
        "double",
        "  double {var}{{info[{i}].As<v8::Number>()->Value()}};",
    ),
    "v8::Boolean": (
        "bool",
        "  bool {var}{{info[{i}]->IsTrue()}};",
    ),
    "v8::Object": (
        "v8::Local<v8::Object>",
        "  const v8::Local<v8::Object> {var}{{info[{i}].As<v8::Object>()}};",
    ),
    "v8::Function": (
        "v8::Local<v8::Function>",
        "  const v8::Local<v8::Function> {var}{{info[{i}].As<v8::Function>()}};",
    ),
    "v8::Array": (
        "v8::Local<v8::Array>",
        "  const v8::Local<v8::Array> {var}{{info[{i}].As<v8::Array>()}};",
    ),
    "v8::Name": (
        "v8::Local<v8::Name>",
        "  const v8::Local<v8::Name> {var}{{info[{i}].As<v8::Name>()}};",
    ),
}

# For return types:
# If a wrapper type (in deps), use V8SetReturnValue.
# If "string", use V8String.
# If "void"/empty, no return set.

def _make_arg_conversions(args: list, isolate_var: str = "isolate") -> tuple:
    """Generate argument conversion lines and call-arg list for an operation.

    Returns (conversion_lines: str, call_args: str)
    conversion_lines includes newlines; call_args is comma-separated deref names.
    """
    lines = []
    call_names = []
    for i, arg_type in enumerate(args):
        entry = V8_TO_CPP.get(arg_type)
        if entry is None:
            # Unknown type — fallback: pass info[i] directly as v8::Local<v8::Value>
            var = f"arg{i}"
            lines.append(f"  const v8::Local<v8::Value> {var}{{info[{i}]}};")
            call_names.append(var)
            continue
        var = f"arg{i}"
        lines.append(entry[1].format(var=var, isolate=isolate_var, i=i))
        # For v8::String::Utf8Value we need to dereference with *var
        if arg_type == "v8::String":
            call_names.append(f"*{var}")
        else:
            call_names.append(var)

    return "\n".join(lines), ", ".join(call_names)


def _make_return_set(return_type: str, wrapper_types: set,
                     isolate_var: str = "isolate",
                     info_var: str = "info") -> str:
    """Generate the return-value-setting line for an operation.

    Returns a string with trailing newline, or empty string for void.
    """
    if not return_type or return_type == "void":
        return ""
    if return_type in wrapper_types:
        return f"  embedder::V8SetReturnValue({info_var}, result);\n"
    if return_type == "string":
        return f"  {info_var}.GetReturnValue().Set(embedder::V8String({isolate_var}, result.c_str()));\n"
    # fallback: try V8SetReturnValue (handles primitive types)
    return f"  {info_var}.GetReturnValue().Set(result);\n"


# ──────────────────────────────────────────────────────────────────────
# Interface definition parsing
# ──────────────────────────────────────────────────────────────────────

class InterfaceDef:
    """Parsed interface definition from JSON."""

    def __init__(self, data: dict):
        self.namespace = data.get("namespace", "qtv8")

        iface = data["interface"]
        self.name = iface["name"]
        self.parent = iface.get("parent")
        self.tag = iface.get("tag", 0)
        self.max_subclass_tag = iface.get("max_subclass_tag", 0)

        ctor = data.get("constructor", {})
        self.ctor_name = ctor.get("name", self.name)
        self.ctor_length = ctor.get("length", 0)
        self.ctor_custom = ctor.get("custom", False)
        self.ctor_args = ctor.get("args", [])

        self.properties = data.get("properties", [])
        self.exposed_constructs = data.get("exposed_constructs", [])
        self.dependencies = data.get("dependencies", [])


# ──────────────────────────────────────────────────────────────────────
# Code generation
# ──────────────────────────────────────────────────────────────────────

def generate_v8_header(defn: InterfaceDef, v8_include_prefix: str = "src/interface/") -> str:
    """Generate v8_{name}.h — includes both raw and v8_ dep headers."""
    extra_parts = []
    for dep in defn.dependencies:
        if dep != defn.name:
            dep_snake = to_snake_case(dep)
            extra_parts.append(f'#include "src/interface/{dep_snake}.h"')
            extra_parts.append(f'#include "{v8_include_prefix}v8_{dep_snake}.h"')
    extra = "\n".join(extra_parts)
    if extra:
        extra = "\n" + extra + "\n"

    return _cleanup_spacing(V8_HEADER_TEMPLATE.format(
        namespace=defn.namespace,
        name=defn.name,
        name_lower=to_snake_case(defn.name),
        tag=defn.tag,
        max_subclass_tag=defn.max_subclass_tag,
        extra_includes=extra,
    ))


def generate_v8_cpp(defn: InterfaceDef, v8_include_prefix: str = "src/interface/") -> str:
    """Generate v8_{name}.cpp — includes raw class header + all v8_ dep headers."""
    name = defn.name
    name_lower = to_snake_case(name)

    dep_parts = []
    for dep in defn.dependencies:
        if dep != name:
            dep_snake = to_snake_case(dep)
            dep_parts.append(f'#include "src/interface/{dep_snake}.h"')
            dep_parts.append(f'#include "{v8_include_prefix}v8_{dep_snake}.h"')
    dep_includes = "\n".join(dep_parts)

    callbacks = _gen_callbacks(defn)

    exposed = ""
    for ec in defn.exposed_constructs:
        exposed += EXPOSED_CONSTRUCT.format(type_name=ec["type"]) + "\n"
    exposed = exposed.strip()

    install = _gen_install_template(defn)

    return _cleanup_spacing(V8_CPP_TEMPLATE.format(
        namespace=defn.namespace,
        name=name,
        name_lower=name_lower,
        v8_include_prefix=v8_include_prefix,
        dep_includes=dep_includes,
        callbacks=callbacks.strip(),
        exposed_construct_callbacks=exposed,
        install_template=install.strip(),
    ))


def _gen_callbacks(defn: InterfaceDef) -> str:
    name = defn.name
    parts = []

    # ── Constructor callback ──
    if defn.ctor_custom:
        parts.append(CUSTOM_CONSTRUCT.format(
            name=name, name_lower=to_snake_case(name)))
    elif not defn.ctor_args:
        parts.append(ILLEGAL_CONSTRUCT.format(name=name))
    else:
        check_args = ", ".join(
            f"embedder::ArgItem<{a}>" for a in defn.ctor_args)
        ctor_conv_lines, ctor_call_names = _make_arg_conversions(defn.ctor_args)
        ctor_convert = ctor_conv_lines + "\n" if ctor_conv_lines else ""
        ctor_call_args = ", " + ctor_call_names if ctor_call_names else ""
        parts.append(CONSTRUCT_WITH_ARGS.format(
            name=name, check_args=check_args,
            ctor_arg_convert=ctor_convert,
            ctor_call_args=ctor_call_args))

    # ── Known wrapper types (return as pointer) ──
    wrapper_types = {name} | set(defn.dependencies)

    # ── Attribute / Operation callbacks ──
    for prop in defn.properties:
        kind = prop.get("kind", "attribute")
        prop_name = prop["name"]
        pascal = to_pascal_case(prop_name)
        return_type = prop.get("return", "void")
        is_custom = prop.get("custom", False)
        return_is_ptr = return_type in wrapper_types
        ptr_suffix = "*" if return_is_ptr else ""

        if kind == "attribute":
            parts.append(ATTR_GETTER.format(
                name=name, PascalProp=pascal,
                return_type=return_type, ptr_suffix=ptr_suffix,
            ))
            if prop.get("writable", False):
                parts.append(ATTR_SETTER.format(
                    name=name, PascalProp=pascal,
                    return_type=return_type,
                ))

        elif kind == "operation":
            args = prop.get("args", [])
            check_args = ", ".join(
                f"embedder::ArgItem<{a}>" for a in args) if args else ""

            if args:
                check_block = (
                    f"  if (!embedder::CheckRequireArgs<{check_args}>(info)) {{\n"
                    f"    return;\n"
                    f"  }}\n")
            else:
                check_block = ""

            if is_custom:
                body = OPERATION_BODY_CUSTOM.format(
                    name=name, prop_name=prop_name)
            else:
                arg_convert, call_args = _make_arg_conversions(args)
                return_set = _make_return_set(return_type, wrapper_types)
                if not return_type or return_type == "void":
                    call_line = f"  blink_receiver->{pascal}({call_args});"
                else:
                    call_line = f"  auto result{{blink_receiver->{pascal}({call_args})}};"
                body = OPERATION_BODY_AUTO.format(
                    arg_convert=arg_convert + "\n" if arg_convert else "",
                    call_line=call_line,
                    return_set=return_set,
                )

            parts.append(OPERATION.format(
                name=name, PascalProp=pascal,
                check_block=check_block, custom_body=body,
            ))

    return "\n".join(parts)


def _gen_install_template(defn: InterfaceDef) -> str:
    name = defn.name

    # ── Constructor ──
    if defn.ctor_custom:
        ctor_setup = (
            f"  // constructor is custom — see {to_snake_case(name)}.cpp\n")
    else:
        ctor_setup = (
            f"  interface_function_template->SetCallHandler("
            f"{name}ConstructCallback);\n"
            f"  interface_function_template->SetLength({defn.ctor_length});\n"
        )

    # ── Attributes ──
    attr_lines = []
    for prop in defn.properties:
        if prop.get("kind") != "attribute":
            continue
        pascal = to_pascal_case(prop["name"])
        dep = prop.get("dep", "kPrototype")
        setter = f"{name}{pascal}AttributeSetCallback" if prop.get("writable") else "nullptr"
        attr_lines.append(
            f'      {{"{prop["name"]}", {name}{pascal}AttributeGetCallback, {setter}, '
            f'v8::PropertyAttribute::ReadOnly,\n'
            f'       embedder::Dependence::{dep}}},'
        )

    install_attrs = ""
    if attr_lines:
        install_attrs = (
            "  constexpr embedder::AttributeConfig attrs[]{\n"
            + "\n".join(attr_lines) + "\n"
            "  };\n"
            "  embedder::InstallAttributes(isolate, interface_template, signature, attrs);"
        )

    # ── Operations ──
    op_lines = []
    for prop in defn.properties:
        if prop.get("kind") != "operation":
            continue
        pascal = to_pascal_case(prop["name"])
        length = prop.get("length", 0)
        dep = prop.get("dep", "kPrototype")
        op_lines.append(
            f'      {{"{prop["name"]}", {length}, '
            f'{name}{pascal}OperationCallback, '
            f'v8::PropertyAttribute::DontDelete,\n'
            f'       embedder::Dependence::{dep}}},'
        )

    install_ops = ""
    if op_lines:
        install_ops = (
            "  constexpr embedder::OperationConfig operas[]{\n"
            + "\n".join(op_lines) + "\n"
            "  };\n"
            "  embedder::InstallOperations(isolate, interface_template, signature, operas);"
        )

    # ── Exposed constructs ──
    ec_lines = []
    for ec in defn.exposed_constructs:
        dep = ec.get("dep", "kInstance")
        ec_lines.append(
            f'      {{"{ec["name"]}", {ec["type"]}ExposedConstructCallback,\n'
            f'       embedder::Dependence::{dep}}},'
        )

    install_exposed = ""
    if ec_lines:
        install_exposed = (
            "  constexpr embedder::ExposedConstructConfig exposedConstructs[]{\n"
            + "\n".join(ec_lines) + "\n"
            "  };\n"
            "  embedder::InstallExposedConstructs(isolate, interface_template,\n"
            "                                     exposedConstructs);"
        )

    return INSTALL_TEMPLATE.format(
        name=name,
        ctor_setup=ctor_setup,
        install_attrs=install_attrs,
        install_ops=install_ops,
        install_exposed=install_exposed,
    )


# ──────────────────────────────────────────────────────────────────────
# Main
# ──────────────────────────────────────────────────────────────────────

def main():
    parser = argparse.ArgumentParser(
        description="Generate V8 bridge C++ code from JSON interface definitions"
    )
    parser.add_argument(
        "input", help="Path to the JSON interface definition file")
    parser.add_argument(
        "--output-dir", "-o",
        help="Output directory for generated files (default: same dir as JSON). "
             "When specified, v8_ includes use bare filenames for build-dir resolution.")
    parser.add_argument(
        "--dry-run", action="store_true",
        help="Print generated code without writing files")
    args = parser.parse_args()

    json_path = Path(args.input).resolve()
    if not json_path.exists():
        print(f"Error: file not found: {json_path}", file=sys.stderr)
        sys.exit(1)

    with open(json_path, "r", encoding="utf-8") as f:
        data = json.load(f)

    defn = InterfaceDef(data)

    # Determine output directory and v8 include prefix
    if args.output_dir:
        out_dir = Path(args.output_dir).resolve()
        v8_include_prefix = ""  # bare filenames, resolved via build-dir -I
    else:
        out_dir = json_path.parent
        v8_include_prefix = "src/interface/"  # source-tree relative paths

    header_code = generate_v8_header(defn, v8_include_prefix)
    cpp_code = generate_v8_cpp(defn, v8_include_prefix)

    name_lower = to_snake_case(defn.name)
    h_path = out_dir / f"v8_{name_lower}.h"
    cpp_path = out_dir / f"v8_{name_lower}.cpp"

    if args.dry_run:
        print(f"=== Would write: {h_path} ===")
        print(header_code)
        print(f"\n=== Would write: {cpp_path} ===")
        print(cpp_code)
    else:
        out_dir.mkdir(parents=True, exist_ok=True)
        h_path.write_text(header_code, encoding="utf-8")
        cpp_path.write_text(cpp_code, encoding="utf-8")
        cpp_path.write_text(cpp_code, encoding="utf-8")
        print(f"Generated: {h_path}")
        print(f"Generated: {cpp_path}")


if __name__ == "__main__":
    main()
