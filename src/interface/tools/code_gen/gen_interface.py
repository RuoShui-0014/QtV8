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
from code_template import *
from type_map import *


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
                prev_lower = s[i - 1].islower()
                next_lower = i + 1 < len(s) and s[i + 1].islower()
                if prev_lower or next_lower:
                    result.append('_')
            result.append(ch.lower())
        else:
            result.append(ch)
    return ''.join(result)


def _cleanup_spacing(text: str) -> str:
    return re.sub(r'\n{3,}', '\n\n', text)


# ──────────────────────────────────────────────────────────────────────
# Interface definition parsing
# ──────────────────────────────────────────────────────────────────────

class InterfaceDef:
    """Parsed interface definition from JSON."""

    def __init__(self, data: dict):
        self.namespace = data["namespace"]
        iface = data["interface"]
        self.name = iface["name"]
        self.parent = iface.get("parent")
        self.tag = iface.get("tag", 0)
        self.max_subclass_tag = iface.get("max_subclass_tag", 0)
        self.flags = iface.get("flags", [])

        self.constructor = data.get("constructor", {})
        self.handler = data.get("handler", [])
        self.attributes = data.get("attributes", [])
        self.operations = data.get("operations", [])
        self.exposed_constructs = data.get("exposed_constructs", [])
        self.ref_table = []
        dependencies = []
        if self.parent:
            dependencies.append(self.parent)

        for attr in self.attributes:
            ret = attr.get("return", "")
            if ret and ret not in IdlCppMap:
                dependencies.append(ret)

        for oper in self.operations:
            for arg in oper.get("args", []):
                if arg and arg not in IdlCppMap:
                    dependencies.append(arg)
            ret = oper.get("return", "")
            if ret and ret not in IdlCppMap:
                dependencies.append(ret)

        for exp_cstr in self.exposed_constructs:
            typ = exp_cstr.get("type", "")
            if typ and typ not in IdlCppMap:
                dependencies.append(typ)

        dependencies = list(set(dependencies))
        self.dependencies = [item for item in dependencies if item and item != self.name]

# ──────────────────────────────────────────────────────────────────────
# Code generation
# ──────────────────────────────────────────────────────────────────────

def generate_v8_header(defn: InterfaceDef, v8_include_prefix: str = "core/") -> str:
    """Generate v8_{name}.h — includes both raw and v8_ dep headers."""
    return _cleanup_spacing(V8_HEADER_TEMPLATE.format(
        namespace=defn.namespace,
        name=defn.name,
        name_lower=to_snake_case(defn.name),
        tag=defn.tag,
        max_subclass_tag=defn.max_subclass_tag,
    ))

def generate_v8_cpp(defn: InterfaceDef, v8_include_prefix: str = "core/") -> str:
    """Generate v8_{name}.cpp — includes raw class header + all v8_ dep headers."""
    name = defn.name
    name_lower = to_snake_case(name)

    # 生成头文件
    dep_parts = []
    for dependency in defn.dependencies:
        dep_snake = to_snake_case(dependency)
        dep_parts.append(f'#include "v8_{dep_snake}.h"')
        dep_parts.append(f'#include "{dep_snake}.h"')

    dep_includes = "\n".join(dep_parts)

    # 生成构造函数代码
    callbacks = _gen_callbacks(defn)

    # 
    exposed = ""
    for ec in defn.exposed_constructs:
        exposed += EXPOSED_CONSTRUCT.format(type_name=ec["type"]) + "\n"
    exposed = exposed.strip()

    # 生成设置模板属性函数
    install_template = _gen_install_template(defn)
    install_context = _gen_install_context(defn)
    return _cleanup_spacing(V8_CPP_TEMPLATE.format(
        namespace=defn.namespace,
        name=name,
        name_lower=name_lower,
        parent=f"V8{defn.parent}::GetWrapperTypeInfo()" if defn.parent else "nullptr",
        v8_include_prefix=v8_include_prefix,
        dep_includes=dep_includes,
        callbacks=callbacks.strip(),
        exposed_construct_callbacks=exposed,
        install_template=install_template.strip(),
        install_context=install_context.strip(),
        ref_table=_gen_ref_table(defn),
    ))

def get_return_type(idl_type: str) -> str:
        return_is_ptr = idl_type not in IdlCppMap.keys()
        return f"{idl_type}" if return_is_ptr else IdlCppMap[idl_type]

# 
def get_check_arg_type(cpp_type: str) -> str:
    if have_native_type(cpp_type=cpp_type):
        return cpp_type
    else:
        return f"V8{cpp_type}"

# 根据idl类型分别返回c++必要参数和可选类型，
def cpp_args_type(args_type: list = []) -> tuple:
    require_args = []
    option_args = []
    for arg in args_type:
        if arg[0] != "?":
            require_args.append(arg if not arg in IdlCppMap.keys() else IdlCppMap[arg])
        else:
            arg = arg[1:]
            require_args.append(arg if not arg in IdlCppMap.keys() else IdlCppMap[arg])
    return require_args, option_args

def _make_arg_conversions(cpp_type_args: list, flags: list) -> tuple:
    """Generate argument conversion lines and call-arg list for an operation.

    Returns (conversion_lines: str, call_args: str)
    conversion_lines includes newlines; call_args is comma-separated deref names.
    """
    lines = []
    call_names = []
    if "ScriptState" in flags:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};\n")
        call_names.append("script_state")
    for i, arg_type in enumerate(cpp_type_args):
        var = f"arg{i}"
        lines.append(f"  auto&& {var}{{embd::V8GetArgValue<{get_check_arg_type(arg_type)}>(info, info[{i}])}};")
        call_names.append(var)
    return "\n".join(lines), ", ".join(call_names)

def _make_getter_arg_conversions(flags: list) -> tuple:
    lines = []
    call_names = []
    if "ScriptState" in flags:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};\n")
        call_names.append("script_state")
    return "\n".join(lines), ", ".join(call_names)

def _make_setter_arg_conversions(cpp_type: str, flags: list) -> tuple:
    lines = []
    call_names = []
    if "ScriptState" in flags:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};\n")
        call_names.append("script_state")
    lines.append(f"auto&& set_value{{embd::V8GetArgValue<{get_check_arg_type(cpp_type)}>(info, info[0])}};")
    call_names.append("set_value")
    return "\n".join(lines), ", ".join(call_names)

def _make_return_set(return_type: str, wrapper_types: set, info_var: str = "info") -> str:
    """Generate the return-value-setting line for an operation.

    Returns a string with trailing newline, or empty string for void.
    """
    if not return_type or return_type == "void":
        return ""
    return f"  embd::V8SetReturnValue({info_var}, result);\n"

# 生成必要参数检查代码
def gen_check_code(require_args: list = []) -> str:
    check_args = ", ".join(
        f"embd::ArgItem<{arg if any(arg in str(value) for value in IdlCppMap.values()) else f"V8{arg}"}>" for arg in require_args)
    check_code = f"if (!embd::CheckRequireArgs<{check_args}>(info)) {{ return; }}\n" if check_args else ""
    return check_code

def _gen_callbacks(defn: InterfaceDef) -> str:
    name = defn.name
    parts = []

    # 生成构造函数回调
    if not "NoInterfaceObject" in defn.flags:
        if not "Illegal" in defn.constructor.get("flags", []):
            require_args, option_args = cpp_args_type(defn.constructor.get("args", []))
            check_block = gen_check_code(require_args)
            arg_convert, call_args = _make_arg_conversions(require_args, defn.constructor.get("flags", []))
            parts.append(CONSTRUCT_WITH_ARGS.format(
                name=name, check_block=check_block,
                arg_convert=arg_convert,
                call_args=call_args))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>({name}ConstructCallback)")

    # ── Known wrapper types (return as pointer) ──
    wrapper_types = {name}

    # 生成属性访问器getter/setter回调
    for prop in defn.attributes:
        prop_name = prop["name"]
        pascal = to_pascal_case(prop_name)
        idl_type = prop.get("return", "void")
        return_type = get_return_type(idl_type)
        arg_convert, call_args = _make_getter_arg_conversions(prop.get("flags", []))
        parts.append(ATTR_GETTER.format(
            name=name, PascalProp=pascal,
            arg_convert=arg_convert,
            call_args=call_args,
        ))
        defn.ref_table.append(f"reinterpret_cast<intptr_t>({name}{pascal}AttributeGetterCallback)")
        if prop.get("writable", False):
            check_block = gen_check_code([return_type])
            arg_convert, call_args = _make_setter_arg_conversions(return_type, prop.get("flags", []))
            parts.append(ATTR_SETTER.format(
                name=name, PascalProp=pascal,
                check_block=check_block,
                arg_convert=arg_convert,
                call_args=call_args,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>({name}{pascal}AttributeSetterCallback)")

    # 生成操作回调
    for prop in defn.operations:
        prop_name = prop["name"]
        require_args, option_args = cpp_args_type(prop.get("args", []))
        check_block = gen_check_code(require_args)
        arg_convert, call_args = _make_arg_conversions(require_args, prop.get("flags", []))
        ret = prop.get("return")
        return_type = get_return_type(ret) if ret else "void"
        return_set = _make_return_set(return_type, wrapper_types)
        pascal = to_pascal_case(prop_name)
        if not return_type or return_type == "void":
            call_line = f"  receiver->{pascal}({call_args});"
        else:
            call_line = f"  auto&& result{{receiver->{pascal}({call_args})}};"
        call_body = OPERATION_BODY_AUTO.format(
            arg_convert=arg_convert,
            call_line=call_line,
            return_set=return_set,
        )
        parts.append(OPERATION.format(
            name=name, PascalProp=pascal,
            check_block=check_block, call_body=call_body,
        ))
        defn.ref_table.append(f"reinterpret_cast<intptr_t>({name}{pascal}OperationCallback)")

    return "\n".join(parts)

def _gen_install_template(defn: InterfaceDef) -> str:
    name = defn.name
    ctor_setup = ""

    parent_template = ""
    if defn.parent:
        parent_template = PARENT_TEMPLATE
    else:
        parent_template = PARENT_EMPTY_TEMPLATE

    # ── Constructor ──
    if not "NoInterfaceObject" in defn.flags:
        if not "Illegal" in defn.constructor.get("flags", []):
            ctor_args = defn.constructor.get("args", [])
            ctor_setup = (
                f"interface_function_template->SetCallHandler("
                f"{name}ConstructCallback);\n"
                f"interface_function_template->SetLength({len(ctor_args)});\n"
            )

    # ── Attributes ──
    attr_lines = []
    for prop in defn.attributes:
        pascal = to_pascal_case(prop["name"])
        flags = prop.get("flags", [])
        for flag in flags:
            if flag in ["kPrototype", "kInstance"]:
                setter = f"{name}{pascal}AttributeSetterCallback" if prop.get("writable") else "nullptr"
                attr_lines.append(
                    f'{{"{prop["name"]}", {name}{pascal}AttributeGetterCallback, {setter}, '
                    f'v8::PropertyAttribute::ReadOnly,\n'
                    f'       embd::Dependence::{flag}}},'
                )

    install_attrs = ""
    if attr_lines:
        install_attrs = (
            "constexpr embd::AttributeConfig attrs[]{\n"
            + "\n".join(attr_lines) + "\n"
            "};\n"
            "embd::InstallAttributes(isolate, interface_template, signature, attrs);"
        )

    # ── Operations ──
    op_lines = []
    for prop in defn.operations:
        pascal = to_pascal_case(prop["name"])
        length = len(prop.get("args", []))
        flags = prop.get("flags", [])
        for flag in flags:
            if flag in ["kPrototype", "kInstance"]:
                op_lines.append(
                    f'      {{"{prop["name"]}", {length}, '
                    f'{name}{pascal}OperationCallback, '
                    f'v8::PropertyAttribute::DontDelete,\n'
                    f'       embd::Dependence::{flag}}},'
                )

    install_ops = ""
    if op_lines:
        install_ops = (
            "constexpr embd::OperationConfig operas[]{\n"
            + "\n".join(op_lines) + "\n"
            "};\n"
            "embd::InstallOperations(isolate, interface_template, signature, operas);"
        )

    # ── Exposed constructs ──
    ec_lines = []
    for ec in defn.exposed_constructs:
        flags = ec.get("flags", [])
        for flag in flags:
            if flag in ["kPrototype", "kInstance"]:
                ec_lines.append(
                    f'      {{"{ec["name"]}", {ec["type"]}ExposedConstructCallback,\n'
                    f'       embd::Dependence::{flag}}},'
                )

    install_exposed = ""
    if ec_lines:
        install_exposed = (
            "constexpr embd::ExposedConstructConfig exposedConstructs[]{\n"
            + "\n".join(ec_lines) + "\n"
            "};\n"
            "embd::InstallExposedConstructs(isolate, interface_template,\n"
            "                                     exposedConstructs);"
        )

    signature = ""
    if install_attrs or install_ops or install_exposed:
        signature = "const v8::Local<v8::Signature> signature{v8::Local<v8::Signature>::Cast(interface_template)};"

    return INSTALL_TEMPLATE.format(
        name=name,
        parent_template=parent_template,
        ctor_setup=ctor_setup,
        signature = signature,
        install_attrs=install_attrs,
        install_ops=install_ops,
        install_exposed=install_exposed,
    )

def _gen_install_context(defn: InterfaceDef) -> str:
    name = defn.name
    parent_template = ""
    install_bodys = []
    parent_template = ""
    if defn.parent:
        parent_template = PARENT_TEMPLATE
    else:
        parent_template = PARENT_EMPTY_TEMPLATE
    if "NoInterfaceObject" in defn.flags:
        install_bodys.append("""  prototype_object
      ->Delete(context, embd::V8AtomicString(isolate, "constructor"))
      .ToChecked();""")

    return INSTALL_CONTEXT.format(
        name=name,
        parent_template=parent_template,
        install_body="\n".join(install_bodys)
    )

def _gen_ref_table(defn: InterfaceDef) -> str:
    name = defn.name
    defn.ref_table.insert(0, f"reinterpret_cast<intptr_t>(V8{name}::GetWrapperTypeInfo())")
    table_body = ",\n".join(defn.ref_table)
    return REF_TABLE.format(name=name, table_body=table_body)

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
