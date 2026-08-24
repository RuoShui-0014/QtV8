import json
import json5
import sys
import argparse
from pathlib import Path
from code_template import *
from type_map import *
from utils import *

class InterfaceDef:
    """Parsed interface definition from JSON."""

    def __init__(self, data: dict):
        self.namespace = data.get("namespace", "")
        self.iface = data.get("interface", {})
        self.name = self.iface.get("name", "")
        if self.name == "":
            raise ValueError("prototype can not is null string.")
        class_name = self.iface.get("class_name", "")
        self.class_name = class_name if class_name else self.name
        self.parent = self.iface.get("parent")
        self.tag = self.iface.get("tag", 0)
        self.max_subclass_tag = self.iface.get("max_subclass_tag", 0)
        self.flags = self.iface.get("flags", [])

        self.structs = data.get("structs", [])
        self.constructor = data.get("constructor", {})
        self.handlers = data.get("handlers", [])
        self.constants = data.get("constants", [])
        self.attributes = data.get("attributes", [])
        self.operations = data.get("operations", [])
        self.exposed_constructs = data.get("exposed_constructs", [])
        self.ref_table = []

        dependencies = []
        if self.parent:
            dependencies.append(self.parent)
        for struct in self.structs:
            for item in struct.get("fields", []):
                arg = get_absolute_idl_type(item.get("type", ""))
                if not is_base_idl_type(arg):
                    dependencies.append(arg)
        for arg in self.constructor.get("args", []):
            arg = get_absolute_idl_type(arg)
            if not is_base_idl_type(arg):
                dependencies.append(arg)
        for attr in self.attributes:
            ret = get_absolute_idl_type(attr.get("return", ""))
            if not is_base_idl_type(ret):
                dependencies.append(ret)
        for oper in self.operations:
            for arg in oper.get("args", []):
                arg = get_absolute_idl_type(arg)
                if not is_base_idl_type(arg):
                    dependencies.append(arg)
            ret = get_absolute_idl_type(oper.get("return", ""))
            if not is_base_idl_type(ret):
                dependencies.append(ret)
        for exp_cstr in self.exposed_constructs:
            typ = exp_cstr.get("type", "")
            if not is_base_idl_type(typ):
                dependencies.append(typ)
        dependencies = list(set(dependencies))
        self.dependencies = [item for item in dependencies if item and item != self.name]


# 根据json文件名和接口名实现的映射对象
g_name_map = {}
def _build_name_map(cache_file: Path = None) -> dict:
    global g_name_map
    if cache_file is None:
        script_dir = Path(__file__).resolve().parent.parent.parent.parent.parent          # .../json_gen_cpp
        cache_file = script_dir / "build/gen/v8_bindings/interface_name_map.json"
    if cache_file.exists():
        with open(cache_file, "r", encoding="utf-8") as f:
            g_name_map = json.load(f)
            return g_name_map

# 获取接口名的小写形式 — 优先从文件名映射查找, 回退到算法转换。
def to_lowercase(class_name: str) -> str:
    result = []
    for i, ch in enumerate(class_name):
        if ch.isupper():
            if i > 0:
                prev_lower = class_name[i - 1].islower()
                next_lower = i + 1 < len(class_name) and class_name[i + 1].islower()
                if prev_lower or next_lower:
                    result.append("_")
            result.append(ch.lower())
        else:
            result.append(ch)
    return "".join(result)
def get_name_lowercase(iface_name: str, class_name: str) -> str:
    global g_name_map

    if iface_name in g_name_map.keys():
        return g_name_map[iface_name].get("file_name")
    # 回退: PascalCase → snake_case
    name = class_name if class_name else iface_name
    return to_lowercase(name)

def get_define_cpp_type(idl_type: str, is_arg = True) -> str:
    idl_type = "undefined" if not idl_type else idl_type
    if is_optional_type(idl_type):
        idl_type = get_optional_type(idl_type)
    cpp_type = ""
    if is_base_idl_type(idl_type):
        cpp_type = get_cpp_type_by_idl(idl_type)
        if is_arg and cpp_type == "embd::String":
            cpp_type = "const embd::String&"
        if is_arg and cpp_type == "std::vector<embd::ScriptValue>":
            cpp_type = "const std::vector<embd::ScriptValue>&"
        return cpp_type
    else:
        if is_function_type(idl_type):
            idl_type = get_function_type(idl_type)
            return get_cpp_type_by_idl(idl_type) + "*"
        elif is_promise_type(idl_type):
            idl_type = get_promise_type(idl_type)
            return f"embd::ScriptPromise<{get_cpp_type_by_idl(idl_type)}>"
        elif is_array_type(idl_type):
            idl_type = get_array_type(idl_type)
            if is_arg:
                return f"const std::vector<{get_cpp_type_by_idl(idl_type)}{"" if is_base_idl_type(idl_type) else "*"}>&"
            else:
                return f"std::vector<{get_cpp_type_by_idl(idl_type)}{"" if is_base_idl_type(idl_type) else "*"}>"
        return get_cpp_type_by_idl(idl_type) + "*"
    
def generate_cpp_header(defn: InterfaceDef) -> str:
    global g_name_map
    class_name = defn.class_name
    deps_headers = [f"#include \"embedder/script_value.h\""]
    declaration_class = []
    parent_class_name = defn.parent
    if defn.parent:
        deps_headers.append(f"#include \"{get_name_lowercase(parent_class_name, "")}.h\"")
    else:
        parent_class_name = "embd::ScriptWrappable"
        deps_headers.append(f"#include \"embedder/script_wrappable.h\"")
    for dep in defn.dependencies:
        if dep == parent_class_name:
            continue
        declaration_class.append(f"class {dep};")

    functions = []
    if not defn.iface.get("NoInterfaceObject", False) and not defn.constructor.get("Illegal", False):
        args = []
        if defn.constructor.get("ScriptState", False):
            args.append("embd::ScriptState* script_state")
        if defn.constructor.get("ExceptionState", False):
            args.append("embd::ExceptionState& exception_state")
        i = 0
        for idl_type in defn.constructor.get("args", []):
            args.append(f"{get_define_cpp_type(idl_type)} arg_{i}{" = {}" if is_optional_type(idl_type) else ""}")
            i += 1
        functions.append(f"static {class_name}* Create({", ".join(args)});")
    for attr in defn.attributes:
        return_type = get_define_cpp_type(attr.get("return", "null"), False)
        func_name = f"{to_pascal_case(attr.get("name", ""))}"
        args = []
        if attr.get("ScriptState", False):
            args.append("embd::ScriptState* script_state")
        if attr.get("ExceptionState", False):
            args.append("embd::ExceptionState& exception_state")
        functions.append(f"{return_type} Get{func_name}({", ".join(args)});")
        if not attr.get("readonly", False):
            args = []
            if attr.get("ScriptState", False):
                args.append("embd::ScriptState* script_state")
            if attr.get("ExceptionState", False):
                args.append("embd::ExceptionState& exception_state")
            args.append(f"{get_define_cpp_type(attr.get("return", "null"))} value")
            functions.append(f"void Set{func_name}({", ".join(args)});")
    for oper in defn.operations:
        return_type = get_define_cpp_type(oper.get("return", "null"), False) if oper.get("return", "null") else "void"
        is_static = oper.get("kInterface", False) or oper.get("static", False)
        func_name = f"{"Static" if is_static else ""}{to_pascal_case(oper.get("name", ""))}"
        args = []
        if oper.get("ScriptState", False):
            args.append("embd::ScriptState* script_state")
        if oper.get("ExceptionState", False):
            args.append("embd::ExceptionState& exception_state")
        i = 0
        for idl_type in oper.get("args", []):
            args.append(f"{get_define_cpp_type(idl_type)} arg_{i}{" = {}" if is_optional_type(idl_type) else ""}")
            i += 1
        functions.append(f"{"static " if is_static else ""}{return_type} {func_name}({", ".join(args)});")

    deps_headers = list(set(deps_headers))
    functions = "\n".join(functions)
    if "embd::ExceptionState" in functions:
            deps_headers.append(f"#include \"embedder/exception_state.h\"")
    if "embd::ScriptState" in functions:
        deps_headers.append(f"#include \"embedder/script_state.h\"")
    if "embd::ScriptPromise" in functions:
        deps_headers.append(f"#include \"embedder/script_promise.h\"")
    if "embd::JSUndefined" in functions:
        deps_headers.append(f"#include \"embedder/v8_traits.h\"")
    return cleanup_spacing(CPP_HEADER.format(
        namespace = defn.namespace,
        class_name = class_name,
        parent_class_name = parent_class_name,
        deps_headers = "\n".join(deps_headers),
        declaration_class = "\n".join(declaration_class),
        functions = functions,
    ))

def generate_cpp_source(defn: InterfaceDef) -> str:
    global g_name_map
    class_name = defn.name
    deps_headers = [f"#include \"{get_name_lowercase(class_name, "")}.h\""]
    parent_class_name = defn.parent if defn.parent else "embd::ScriptWrappable"

    for dep in defn.dependencies:
        if dep == parent_class_name:
            continue
        deps_headers.append(f"#include \"{get_name_lowercase(dep, dep)}.h\"")

    functions = []
    if not defn.iface.get("NoInterfaceObject", False) and not defn.constructor.get("Illegal", False):
        args = []
        if defn.constructor.get("ScriptState", False):
            args.append("embd::ScriptState* script_state")
        if defn.constructor.get("ExceptionState", False):
            args.append("embd::ExceptionState& exception_state")
        i = 0
        for idl_type in defn.constructor.get("args", []):
            args.append(f"{get_define_cpp_type(idl_type)} arg_{i}")
            i += 1
        functions.append(
            f"{class_name}* {class_name}::Create({", ".join(args)}){{\n"
            f"  return embd::MakeThreadCppgcObject<{class_name}>();\n"
            f"}}\n"
        )
    for attr in defn.attributes:
        return_type = get_define_cpp_type(attr.get("return", "null"), False)
        func_name = f"{to_pascal_case(attr.get("name", ""))}"
        args = []
        if attr.get("ScriptState", False):
            args.append("embd::ScriptState* script_state")
        if attr.get("ExceptionState", False):
            args.append("embd::ExceptionState& exception_state")
        functions.append(
            f"{return_type} {class_name}::Get{func_name}({", ".join(args)}){{\n"
            f"  return {{}};\n"
            f"}}\n"
        )
        if not attr.get("readonly", False):
            args = []
            if attr.get("ScriptState", False):
                args.append("embd::ScriptState* script_state")
            if attr.get("ExceptionState", False):
                args.append("embd::ExceptionState& exception_state")
            args.append(f"{get_define_cpp_type(attr.get("return", "null"))} value")
            functions.append(
                f"void {class_name}::Set{func_name}({", ".join(args)}){{\n"
                f"}}\n"
            )
    for oper in defn.operations:
        return_type = get_define_cpp_type(oper.get("return", "null"), False) if oper.get("return", "null") else "void"
        func_name = f"{to_pascal_case(oper.get("name", ""))}"
        args = []
        if oper.get("ScriptState", False):
            args.append("embd::ScriptState* script_state")
        if oper.get("ExceptionState", False):
            args.append("embd::ExceptionState& exception_state")
        i = 0
        for idl_type in oper.get("args", []):
            args.append(f"{get_define_cpp_type(idl_type)} arg_{i}")
            i += 1
        functions.append(
            f"{return_type} {class_name}::{func_name}({", ".join(args)}) {{\n"
            f"}}\n"
        )
    return cleanup_spacing(CPP_SOURCE.format(
        namespace = defn.namespace,
        class_name = class_name,
        parent_class_name = parent_class_name,
        deps_headers = "\n".join(list(set(deps_headers))),
        functions = "\n".join(functions),
    ))

def main():
    parser = argparse.ArgumentParser(
        description="Generate json binding C++ code from a single JSON interface definition"
    )
    parser.add_argument(
        "--input",
        help="Path to .json interface definition file")
    parser.add_argument(
        "--type-map", "-o",
        help="Output directory for generated files. "
             "When specified, v8_ includes use bare filenames for build-dir resolution.")
    parser.add_argument(
        "--dry-run", action="store_true",
        help="Print generated code without writing files")
    args = parser.parse_args()

    input_path = Path(args.input).resolve()
    if not input_path.exists():
        print(f"Error: not found: {input_path}", file=sys.stderr)
        sys.exit(1)

    # 确定输出目录
    if args.type_map:
        type_map = Path(args.type_map).resolve()
    else:
        type_map = input_path.parent

    # 收集所有 JSON 文件
    out_dir = input_path
    if input_path.is_file():
        json_paths = [input_path]
        out_dir = input_path.parent
    else:
        json_paths = sorted(input_path.rglob("*.json"))
    if not json_paths:
        print("No .json files found", file=sys.stderr)
        sys.exit(1)

    # 生成类型映射对象
    _build_name_map(type_map if args.type_map else None)
    
    for json_path in json_paths:
        # 解析单个 JSON 文件
        try:
            raw = json5.loads(json_path.read_text(encoding="utf-8"))
            defn = InterfaceDef(raw)
        except Exception as e:
            print(f"Error: failed to parse {input_path}: {e}", file=sys.stderr)
            sys.exit(1)
        
        # 生成 V8 桥接代码
        header_code = generate_cpp_header(defn)
        cpp_code = generate_cpp_source(defn)
        name_lower = get_name_lowercase(defn.name, defn.class_name)
        h_path = out_dir / f"{name_lower}.h"
        cpp_path = out_dir / f"{name_lower}.cpp"
        if args.dry_run:
            print(f"=== Would write: {h_path} ===")
            print(header_code)
            print(f"\n=== Would write: {cpp_path} ===")
            print(cpp_code)
        else:
            h_path.write_text(header_code, encoding="utf-8")
            cpp_path.write_text(cpp_code, encoding="utf-8")
        print(f"Generated V8 binding files for {defn.name}")

if __name__ == "__main__":
    main()
    