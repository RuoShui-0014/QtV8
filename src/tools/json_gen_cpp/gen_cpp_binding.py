import json
import json5
import sys
import argparse
from pathlib import Path
from code_template import *
from type_map import *
from utils import *


# 根据json文件名和接口名实现的映射对象
g_name_map = {}

# 由各接口级 "Exposed" 规则自动收集的暴露关系（同 idl_gen_cpp）:
#   {目标接口名: [(接口名, class_name), ...]}
g_exposed_constructs = {}

# 缓存中保留给接口信息的键（普通接口名不会使用这些前缀）。
INFO_FILES = "__files__"

def _json_file_snapshot(root_dir: Path) -> dict:
    """参与收集的 .json 文件快照: {相对路径: mtime}。

    用于缓存失效检测：新增 / 修改 / **删除** 任一 .json 文件都会改变快照，
    从而触发缓存重建（纯 mtime 比较无法发现被删除的文件）。
    """
    snapshot = {}
    for json_file in sorted(root_dir.rglob("*.json")):
        try:
            snapshot[str(json_file.relative_to(root_dir))] = json_file.stat().st_mtime
        except OSError:
            pass
    return snapshot


#
# CppHeapPointerTag 自动分配（基于接口继承关系）
#
# 与 idl_gen_cpp/gen_cpp_binding.py 完全同构（保持单一语义源）：
# 每个 Web 接口绑定类（V8{Name}）在 V8 cppgc 堆上占有一个
# v8::CppHeapPointerTag（kThisTag），并声明覆盖自身及全部子孙的 tag 区间
# [kThisTag, kMaxSubclassTag]（kTagRange）。V8 解包（v8::Object::Unwrap →
# ToWrappableUnsafe）会用该区间校验对象类型，因此 tag 必须与接口继承关系
# 一致 —— 父接口的区间要覆盖全部子孙接口，各接口区间互不重叠、连续。
#
# 做法：对整棵接口继承森林做一次 DFS 前序遍历（根与兄弟节点都按接口名
# 排序，保证 json / idl 两条工具链在任意构建环境下产出完全相同的编号），
# 第 n 个访问到的接口 tag = n + _TAG_OFFSET；每个接口的 max_subclass_tag
# 取其子树（含自身）内的最大 tag。低编号区（0..255）预留给 embedder 与
# 手工实现的类（如 addon web 的 16..23），故 _TAG_OFFSET = 256 —— 首个
# 接口从 257 开始。
#
# 注意：接口定义文件里的 "tag" / "max_subclass_tag" 字段不再参与生成
# （保留读取仅为缓存缺失时的兼容回退）。
_TAG_OFFSET = 256


def _ComputeInterfaceTags(interface_parents: dict) -> dict:
    """DFS tag allocation over the whole interface inheritance forest.

    interface_parents: {interface name: parent interface name or None}.
    Returns: {interface name: (tag, max_subclass_tag)} — every interface gets
    a unique tag and max_subclass_tag is the largest tag of its subtree.
    """
    interface_names = set(interface_parents)
    children = {}
    for name, parent in interface_parents.items():
        if parent not in interface_names:
            # 父接口不在本工具链的接口集合内（如手写 C++ 基类）：按根处理，
            # 其子树保持连续编号。
            parent = None
        children.setdefault(parent, []).append(name)

    tag_of = {}
    max_of = {}
    counter = 0

    def dfs(root: str) -> None:
        nonlocal counter
        if root in tag_of:
            return  # 防御环继承等异常数据：每个接口只编号一次。
        counter += 1
        tag = counter + _TAG_OFFSET
        tag_of[root] = tag
        subtree_max = tag
        for child in sorted(children.get(root, ())):
            dfs(child)
            if max_of[child] > subtree_max:
                subtree_max = max_of[child]
        max_of[root] = subtree_max

    for root in sorted(children.get(None, ())):
        dfs(root)
    # 防御：环等异常数据会从根集合漏掉部分接口，兜底补发编号，保证全覆盖。
    for name in sorted(interface_names):
        dfs(name)
    return {name: (tag_of[name], max_of[name]) for name in interface_names}


def _AssignInterfaceTags() -> None:
    """按继承关系给 g_name_map 中的全部 v8_interface 分配 tag。

    分配结果写入各接口的映射项，随 interface_name_map.json 一起缓存；
    单文件生成时直接从缓存读取（见 generate_v8_bindings_header）。
    """
    interface_parents = {
        name: info.get("parent")
        for name, info in g_name_map.items()
        if info.get("type") == "v8_interface"}
    for name, (tag, max_subclass_tag) in _ComputeInterfaceTags(interface_parents).items():
        g_name_map[name]["tag"] = tag
        g_name_map[name]["max_subclass_tag"] = max_subclass_tag


def _CacheHasInterfaceTags(data: dict) -> bool:
    """True 当缓存里每个 v8_interface 都带自动分配的 parent/tag 字段。

    旧格式缓存缺少这些字段（尚无按继承关系自动分配的结果），需要重建。
    """
    for info in data.values():
        if not isinstance(info, dict) or info.get("type") != "v8_interface":
            continue
        if not all(key in info for key in ("parent", "tag", "max_subclass_tag")):
            return False
    return True


def build_name_map(root_dir: Path = None, out_dir: Path = None) -> dict:
    global g_name_map, g_exposed_constructs

    cache_file = out_dir / "interface_name_map.json"

    # ── 尝试从缓存加载 ──
    if cache_file.exists():
        try:
            with open(cache_file, "r", encoding="utf-8") as f:
                data = json.load(f)
            # 旧格式缓存（无暴露信息 / 文件快照 / 自动分配的 tag）：重建。
            needs_rebuild = ("__exposed_constructs__" not in data
                             or data.get(INFO_FILES) != _json_file_snapshot(root_dir)
                             or not _CacheHasInterfaceTags(data))
            if not needs_rebuild:
                g_exposed_constructs = data.get("__exposed_constructs__", {})
                g_name_map = {k: v for k, v in data.items()
                              if not k.startswith("__")}
                return g_name_map
        except Exception:
            pass  # 缓存异常则重新构建

    # ── 扫描全部 .json 构建映射 ──
    exposed_raw = []  # [(iface_name, class_name, [exposed targets])]
    for json_file in sorted(root_dir.rglob("*.json")):
        try:
            with open(json_file, "r", encoding="utf-8") as f:
                data = json5.load(f)
            structs = []
            for item in data.get("structs", []):
                class_name = item.get("name", "")
                structs.append(class_name)
                if class_name:
                    g_name_map[class_name] = {
                        "type": "v8_struct",
                        "file_name": to_lowercase(class_name),
                        "class_name": class_name,
                        "iface_name": class_name,
                    }
            iface_name = data.get("interface", {}).get("name", "")
            if iface_name:
                file_name = json_file.stem
                class_name = data.get("interface", {}).get("class_name", "")
                g_name_map[iface_name] = {
                    "type": "v8_interface",
                    "file_name": file_name,
                    "class_name": class_name,
                    "iface_name": iface_name,
                    "structs": structs,
                    # 父接口名（接口继承关系，null 表示根），用于自动分配 tag。
                    "parent": data.get("interface", {}).get("parent"),
                }
                # LegacyNoInterfaceObject: 没有构造函数接口，Exposed 失效，
                # 不作为暴露源收集（同 idl_gen_cpp 的 [LegacyNoInterfaceObject]）。
                if data.get("interface", {}).get("LegacyNoInterfaceObject", False):
                    continue
                exposed = data.get("interface", {}).get("Exposed", [])
                if isinstance(exposed, str):
                    exposed = [exposed] if exposed else []
                # 无 class_name 时回退到接口名（同 InterfaceDef）。
                exposed_raw.append((iface_name, class_name or iface_name, exposed))
        except Exception:
            continue

    # ── 根据 "Exposed" 规则收集暴露关系（目标 = 任意接口名）──
    g_exposed_constructs = {}
    for iface_name, class_name, exposed in exposed_raw:
        for target in exposed:
            if g_name_map.get(target, {}).get("type", "") == "v8_interface":
                g_exposed_constructs.setdefault(target, []).append(
                    (iface_name, class_name))

    # ── 按全量接口的继承关系自动分配 tag/max_subclass_tag ──
    # 写入各接口映射项并随缓存持久化（见 _ComputeInterfaceTags）；
    # 单文件生成时从缓存读取，接口文件里的 "tag"/"max_subclass_tag"
    # 字段不再参与生成。
    _AssignInterfaceTags()

    # ── 写入缓存 (先写临时文件再原子替换, 避免并行构建时竞态) ──
    try:
        out_dir.mkdir(parents=True, exist_ok=True)
        tmp_file = cache_file.with_suffix(".tmp")
        data = dict(g_name_map)
        data["__exposed_constructs__"] = {
            target: [list(pair) for pair in pairs]
            for target, pairs in g_exposed_constructs.items()}
        data[INFO_FILES] = _json_file_snapshot(root_dir)
        with open(tmp_file, "w", encoding="utf-8") as f:
            json.dump(data, f, ensure_ascii=False, indent=2)
        tmp_file.replace(cache_file)
    except Exception:
        pass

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


# ──────────────────────────────────────────────────────────────────────
# Interface definition parsing
# ──────────────────────────────────────────────────────────────────────
class InterfaceDef:
    def __init__(self, data: dict):
        self.namespace = data.get("namespace", "")
        self.iface = data.get("interface", {})
        self.name = self.iface.get("name", "")
        if self.name == "":
            raise ValueError("prototype name can not be null string.")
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
        # 接口级 "Exposed" 规则（同 .idl 的 [Exposed=...]），暴露关系由
        # build_name_map 自动收集到 g_exposed_constructs。
        exposed = self.iface.get("Exposed", [])
        self.exposed = exposed if isinstance(exposed, list) else ([exposed] if exposed else [])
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
        # "Exposed" 规则收集到的暴露到此接口的对象也作为依赖
        # （生成 v8_ 依赖头 include）。
        for exposed_name, exposed_class in g_exposed_constructs.get(self.name, []):
            dependencies.append(exposed_name)
        dependencies = list(set(dependencies))
        # 排序保证依赖头 include 顺序确定（set 迭代顺序随进程哈希随机，
        # 会导致同样的输入生成不同字节的 .cpp；idl 工具链同款排序）。
        self.dependencies = sorted(item for item in dependencies
                                   if item and item != self.name)

# ──────────────────────────────────────────────────────────────────────
# Code generation
# ──────────────────────────────────────────────────────────────────────
def handler_name(idl_type):
    if idl_type in [ "int16", "uint16", "int32", "uint32", "int64", "uint64", "short", "unsigned short", "long", "unsigned long", "long long", "unsigned long long" ]:
        return "Indexed"
    if idl_type == "string":
        return "Named"

def handler_key(idl_type):
    if idl_type in [ "int16", "uint16", "int32", "uint32", "int64", "uint64", "short", "unsigned short", "long", "unsigned long", "long long", "unsigned long long" ]:
        return "uint32_t"
    if idl_type == "string":
        return "v8::Local<v8::Name>"

def generate_v8_bindings_header(defn: InterfaceDef) -> str:
    """Generate v8_{name}.h — includes both raw and v8_ dep headers."""
    class_name = defn.class_name
    # tag/max_subclass_tag 由 build_name_map 按全量接口的继承关系自动分配
    # （见 _ComputeInterfaceTags），以接口名为键缓存在 interface_name_map.json，
    # 单文件生成时从 g_name_map 读取；映射缺失（独立生成不在根目录内的文件等
    # 场景）时回退到定义文件中的显式 tag 字段。
    info = g_name_map.get(defn.name, {})
    tag = info.get("tag", defn.tag)
    max_subclass_tag = info.get("max_subclass_tag", defn.max_subclass_tag)
    callbacks = []
    for prop in defn.handlers:
        idl_type = prop.get("type")
        if prop.get("name") == "getter":
            callbacks.append(f"static v8::Intercepted {handler_name(idl_type)}PropertyGetterCallback"
                             f"({handler_key(idl_type)} v8_property_name, const v8::PropertyCallbackInfo<v8::Value>& info);")
        if prop.get("name") == "setter":
            callbacks.append(f"static v8::Intercepted {handler_name(idl_type)}PropertySetterCallback"
                             f"({handler_key(idl_type)} v8_property_name, v8::Local<v8::Value> v8_property_value, const v8::PropertyCallbackInfo<void>& info);")
        if prop.get("name") == "query":
            callbacks.append(f"static v8::Intercepted {handler_name(idl_type)}PropertyQueryCallback"
                             f"({handler_key(idl_type)} v8_property_name, const v8::PropertyCallbackInfo<v8::Integer>& info);")
        if prop.get("name") == "deleter":
            callbacks.append(f"static v8::Intercepted {handler_name(idl_type)}PropertyDeleterCallback"
                             f"({handler_key(idl_type)} v8_property_name, const v8::PropertyCallbackInfo<v8::Boolean>& info);")
        if prop.get("name") == "enumerator":
            callbacks.append(f"static void {handler_name(idl_type)}PropertyEnumeratorCallback(const v8::PropertyCallbackInfo<v8::Array>& info);")
        if prop.get("name") == "definer":
            callbacks.append(f"static v8::Intercepted {handler_name(idl_type)}PropertyDefinerCallback"
                             f"({handler_key(idl_type)} v8_property_name, const v8::PropertyDescriptor& v8_property_desc, const v8::PropertyCallbackInfo<void>& info);")
        if prop.get("name") == "descriptor":
            callbacks.append(f"static v8::Intercepted {handler_name(idl_type)}PropertyDescriptorCallback"
                             f"({handler_key(idl_type)} v8_property_name, const v8::PropertyCallbackInfo<v8::Value>& info);")
    return cleanup_spacing(V8_HEADER_TEMPLATE.format(
        namespace=defn.namespace,
        class_name=class_name,
        tag=tag,
        max_subclass_tag=max_subclass_tag,
        handler_callbacks="\n".join(callbacks),
    ))

def generate_v8_bindings_source(defn: InterfaceDef) -> str:
    """Generate v8_{name}.cpp — includes raw class header + all v8_ dep headers."""
    global g_name_map

    class_name = defn.class_name
    name_lower = get_name_lowercase(defn.name, class_name)
    dep_includes = [
        f"#include \"{name_lower}.h\"",
        f"#include \"v8_{name_lower}.h\"",
    ]
    for dependency in defn.dependencies:
        dep_lower = get_name_lowercase(dependency, "")
        dep_includes.append(f"#include \"{dep_lower}.h\"")
        if g_name_map.get(dependency, {}).get("type", "") == "v8_interface":
            dep_includes.append(f"#include \"v8_{dep_lower}.h\"")

    # 生成各个回调函数
    callbacks = gen_binding_callbacks(defn)

    # 生成设置模板属性函数
    install_template = _gen_install_template(defn)
    install_context = _gen_install_context(defn)
    return cleanup_spacing(V8_CPP_TEMPLATE.format(
        namespace=defn.namespace,
        class_name=class_name,
        interface_name = defn.name,
        parent_wrapper=f"V8{defn.parent}::GetWrapperTypeInfo()" if defn.parent else "nullptr",
        dep_includes="\n".join(dict.fromkeys(dep_includes)),
        callbacks=callbacks.strip(),
        install_template=install_template.strip(),
        install_context=install_context.strip(),
        ref_table=_gen_ref_table(defn),
    ))

def generate_struct_header(defn: InterfaceDef, struct: dict) -> str:
    class_name = struct.get("name", "")
    deps_headers = []
    declaration_class = []
    properties = []
    for item in struct.get("fields", []):
        property_name = item.get("name", "_")
        property_type = item.get("type", "bool")
        # 类型解析为 IDLType 对象(见 type_map.py): absolute_name 取绝对类型名
        # (剥去 optional 前缀/复合包装/"?" 可空), 因此 "Foo?" 与 "Foo" 生成的
        # C++ 成员一致(可空不改变 C++ 类型, 与 idl 工具链相同)。
        type_info = IDLType(property_type)
        cpp_type = type_info.cpp_type()
        default_value = item.get("default_value", "")
        if cpp_type == "embd::String":
            deps_headers.append("#include \"embedder/emb_string.h\"")
            default_value = f"\"{default_value}\""
        elif cpp_type == "embd::JSUndefined":
            deps_headers.append("#include \"embedder/v8_traits.h\"")
        elif cpp_type == "embd::ScriptValue":
            deps_headers.append("#include \"embedder/script_value.h\"")
        absolute_type = type_info.absolute_name()
        if absolute_type in defn.dependencies:
            default_value = ""  # 接口/结构体类型的成员没有可写死的默认值
        if absolute_type and not is_base_idl_type(absolute_type):
            # 自定义类型(接口/结构体)字段: 前置声明 + cppgc::Member 托管;
            # 数组(vector)按值存放指针元素, 不包 Member(见 generate_struct_source)。
            declaration_class.append(f"class {absolute_type};")
            if not is_array_type(property_type):
                cpp_type = f"cppgc::Member<{cpp_type}>"
        properties.append(f"{cpp_type} {property_name}{f"{{{default_value}}}" if default_value else ""};")
    return cleanup_spacing(STRUCT_DATA_HEADER.format(
        namespace = defn.namespace,
        deps_headers = "\n".join(sorted(set(deps_headers))),
        class_name = class_name,
        declaration_class = "\n".join(sorted(set(declaration_class))),
        properties = "\n".join(properties),
    ))

def generate_struct_source(defn: InterfaceDef, struct: dict) -> str:
    class_name = struct.get("name", "")
    deps_headers = [ "#include \"embedder/check_argument.h\"" ]
    init_properties = []
    fill_properties = []
    fill_values = []
    visitor_properties = []
    i = 0
    for item in struct.get("fields", []):
        property_name = item.get("name", "_")
        property_type = item.get("type", "undefined")
        type_info = IDLType(property_type)
        absolute_type = type_info.absolute_name()
        if absolute_type and not is_base_idl_type(absolute_type):
            # 自定义类型字段依赖其头文件; include 以绝对类型名为准
            # (支持可空 "Foo?" 与复合类型字段)。
            deps_headers.append(f"#include \"{get_name_lowercase(absolute_type, "")}.h\"")
        template_type = ""
        if absolute_type and not is_base_idl_type(absolute_type):
            if is_array_type(property_type):
                pass
            else:
                template_type = "::PointeeType"
                visitor_properties.append(f"visitor->Trace({property_name});")
        init_properties.append(f"using Type_{i} = std::remove_pointer_t<decltype(std::declval<{class_name}>().{property_name}){template_type}>;")
        init_properties.append(
            f"v8::Local<v8::Value> value_{i}{{target->Get(context, embd::V8String(isolate, \"{property_name}\")).ToLocalChecked()}};\n"
            f"if (embd::ArgItem<Type_{i}>::Check(isolate, value_{i})) {{\n"
            f"result->{property_name} = embd::V8GetArgValue<Type_{i}>(isolate, value_{i});\n"
            f"}}"
        )
        i = i + 1
        fill_properties.append(f"\"{property_name}\"")
        fill_values.append(f"embd::ToV8Traits<std::remove_pointer_t<decltype(std::declval<{class_name}>().{property_name}){template_type}>>::ToV8(script_state, {property_name})")
    return cleanup_spacing(STRUCT_DATA_CPP.format(
        namespace = defn.namespace,
        class_name = class_name,
        low_class_name = get_name_lowercase(class_name, ""),
        deps_headers = "\n".join(sorted(set(deps_headers))),
        init_properties = "\n".join(init_properties),
        fill_properties = ", ".join(fill_properties),
        fill_values = ",\n".join(fill_values),
        visitor_properties = "\n".join(visitor_properties),
    ))


# need: 根据idl类型分别返回c++必要参数和可选类型，
# 每项附带 nullable_arg: 该参数是否可空且 C++ 边界可表达 null("string?"/"Foo?",
# 见 type_map.is_nullable_arg_type)——参数检查将放行 JS null/undefined。
def get_args_cpp_type(idl_args_type: list = []) -> tuple:
    require_args = []
    option_args = []
    for arg in idl_args_type:
        nullable_arg = is_nullable_arg_type(arg)
        if is_optional_type(arg):
            option_args.append({"idl": get_optional_type(arg),
                                "cpp": get_type_cpp(arg),
                                "nullable_arg": nullable_arg})
        else:
            require_args.append({"idl": arg, "cpp": get_type_cpp(arg),
                                 "nullable_arg": nullable_arg})
    return require_args, option_args, 

# need: 生成必要参数检查代码
# 可空参数("string?"/"Foo?")使用 embd::NullableArgItem(见 check_argument.h):
# JS null/undefined 合法, 由 V8GetArgValue 转成 Null 态字符串/空指针。
def gen_check_require_args(require_args: list = []) -> str:
    check_items = []
    for arg in require_args:
        nullable = "Nullable" if arg.get("nullable_arg", False) else ""
        check_items.append(f"embd::{nullable}ArgItem<{arg["cpp"]}>")
    check_args = ", ".join(check_items)
    check_block = f"if (!embd::CheckRequireArgs<{check_args}>(info)) {{ return; }}\n" if check_args else ""
    return check_block

# need: 
def _make_construct_call(defn: InterfaceDef, prop: map, require_args: list, option_args: list) -> tuple:
    class_name = defn.class_name
    lines = []
    call_names = []
    script_state = prop.get("ScriptState", False)
    exception_state = prop.get("ExceptionState", False)

    if script_state:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};")
        call_names.append("script_state")
    if exception_state:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")

    i = 0
    for arg_type in require_args:
        var_arg = f"arg{i}"
        lines.append(f"auto&& {var_arg}{{embd::V8GetArgValue<{arg_type["cpp"]}>(info, info[{i}])}};")
        call_names.append(var_arg)
        i += 1

    if len(option_args):
        lines.append(f"if (info.Length() <= {i}) {{")
    lines.append(f"auto&& receiver{{{class_name}::Create({', '.join(call_names)})}};")
    if exception_state:
        lines.append(f"if (exception_state.HadException()) {{ return; }}")
    lines.append(f"receiver->AssociateWithWrapper(isolate, v8_receiver);")
    if len(option_args):
        lines.append("\nreturn;\n}")

    for arg_type in option_args:
        if arg_type["idl"] == "...":
            lines.append(f"if (info.Length() > {i}) {{")
            lines.append(f"auto&& variadic_value{{embd::V8GetVariadicArgValue(info, {i})}};")
            call_names.append(f"variadic_value")
            lines.append(f"auto&& receiver{{{class_name}::Create({', '.join(call_names)})}};")
            lines.append(f"if (exception_state.HadException()) {{ return; }}" if exception_state else "")
            lines.append(f"receiver->AssociateWithWrapper(isolate, v8_receiver);")
            lines.append(f"}}")
            break
        nullable = "Nullable" if arg_type.get("nullable_arg", False) else ""
        check_item = f"embd::{nullable}ArgItem<{arg_type["cpp"]}>"
        var_arg = f"arg{i}"
        lines.append(f"if (!embd::CheckOptionArg<{i}, {check_item}>(info)) {{return;}}")
        lines.append(f"auto&& {var_arg}{{embd::V8GetArgValue<{arg_type["cpp"]}>(info, info[{i}])}};")
        call_names.append(var_arg)
        i += 1
        lines.append(f"if (info.Length() <= {i}) {{")
        lines.append(f"auto&& receiver{{{class_name}::Create({', '.join(call_names)})}};")
        lines.append(f"if (exception_state.HadException()) {{ return; }}" if exception_state else "")
        lines.append(f"receiver->AssociateWithWrapper(isolate, v8_receiver);\nreturn;\n}}")
    return "\n".join(lines)

# need: 
def _make_operation_call(defn: InterfaceDef, prop: map, require_args: list, option_args: list) -> tuple:
    class_name = defn.class_name
    lines = []
    call_names = []
    script_state = prop.get("ScriptState", False)
    exception_state = prop.get("ExceptionState", False)

    ret = prop.get("return")
    return_type = get_type_cpp(ret) if ret else "void"
    no_return = not return_type or return_type == "void"
    # 可空字符串返回值("string?"): C++ 值为 Null 态时以 kNullable 设置成 JS null
    # (embd::String 的对应重载见 embedder/v8_get_set_value.h; 对象类型本身是指针)。
    nullable_suffix = ", embd::V8ReturnValue::kNullable" if is_nullable_string_type(ret) else ""
    set_result = ("" if no_return
                  else f"embd::V8SetReturnValue(info, result{nullable_suffix});")
    rename = prop.get("rename", "")
    pascal = to_pascal_case(rename if rename else prop.get("name", "_"))
    pascal = f"Static{pascal}" if prop.get("static", False) else pascal
    
    if script_state:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};")
        call_names.append("script_state")
    if exception_state:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    i = 0
    for arg_type in require_args:
        var_arg = f"arg{i}"
        lines.append(f"auto&& {var_arg}{{embd::V8GetArgValue<{arg_type["cpp"]}>(info, info[{i}])}};")
        call_names.append(var_arg)
        i += 1

    caller = f"{class_name}::" if prop.get("static", False) else "receiver->"
    if prop.get("kInterface", False):
        caller = f"{class_name}::"

    lines.append(f"if (info.Length() <= {i}) {{" if len(option_args) else "")
    if no_return:
        lines.append(f"{caller}{pascal}({', '.join(call_names)});")
    else:
        lines.append(f"auto&& result{{{caller}{pascal}({', '.join(call_names)})}};")
    lines.append(f"if (exception_state.HadException()) {{ return; }}" if exception_state else "")
    lines.append(set_result)
    lines.append("return;\n}" if len(option_args) else "")

    for arg_type in option_args:
        if arg_type["idl"] == "...":
            lines.append(f"if (info.Length() > {i}) {{")
            lines.append(f"auto&& variadic_value{{embd::V8GetVariadicArgValue(info, {i})}};")
            call_names.append(f"variadic_value")
            if no_return:
                lines.append(f"{caller}{pascal}({', '.join(call_names)});")
            else:
                lines.append(f"auto&& result{{{caller}{pascal}({', '.join(call_names)})}};")
            lines.append(f"if (exception_state.HadException()) {{ return; }}" if exception_state else "")
            lines.append(set_result)
            lines.append(f"}}")
            break
        nullable = "Nullable" if arg_type.get("nullable_arg", False) else ""
        check_item = f"embd::{nullable}ArgItem<{arg_type["cpp"]}>"
        var_arg = f"arg{i}"
        lines.append(f"\nif (!embd::CheckOptionArg<{i}, {check_item}>(info)) {{return;}}")
        lines.append(f"auto&& {var_arg}{{embd::V8GetArgValue<{arg_type["cpp"]}>(info, info[{i}])}};")
        call_names.append(var_arg)
        i += 1
        lines.append(f"if (info.Length() == {i}) {{")
        if no_return:
            lines.append(f"{caller}{pascal}({', '.join(call_names)});")
        else:
            lines.append(f"auto&& result{{{caller}{pascal}({', '.join(call_names)})}};")
        lines.append(f"if (exception_state.HadException()) {{ return; }}" if exception_state else "")
        lines.append(set_result)
        lines.append("return;\n}")
    return "\n".join(lines)

# need: 
def _make_getter_call(prop: map) -> tuple:
    lines = []
    call_names = []
    script_state = prop.get("ScriptState", False)
    exception_state = prop.get("ExceptionState", False)
    if not script_state:
        script_state = "ScriptState" in prop.get("GetCallWith", [])
    if not exception_state:
        exception_state = "ExceptionState" in prop.get("GetCallWith", [])
    if script_state:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};\n")
        call_names.append("script_state")
    if exception_state:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};\n")
        call_names.append("exception_state")

    rename = prop.get("rename", "")
    pascal = f"Get{to_pascal_case(rename if rename else prop.get("name", "_"))}"
    lines.append(f"auto&& return_value{{receiver->{pascal}({", ".join(call_names)})}};")
    # 可空字符串返回值("string?"): 以 kNullable 设置, 使 Null 态转成 JS null。
    nullable_suffix = (", embd::V8ReturnValue::kNullable"
                       if is_nullable_string_type(prop.get("return")) else "")
    lines.append(f"embd::V8SetReturnValue(info, return_value{nullable_suffix});")
    return "\n".join(lines)

# need: 
def _make_setter_call(prop: map) -> tuple:
    lines = []
    call_names = []
    script_state = prop.get("ScriptState", False)
    exception_state = prop.get("ExceptionState", False)
    if not script_state:
        script_state = "ScriptState" in prop.get("SetCallWith", [])
    if not exception_state:
        exception_state = "ExceptionState" in prop.get("SetCallWith", [])
    if script_state:
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};\n"
                     "embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};\n")
        call_names.append("script_state")
    if exception_state:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};\n")
        call_names.append("exception_state")
    lines.append(f"auto&& set_value{{embd::V8GetArgValue<{get_type_cpp(prop.get("return", "undefined"))}>(info, info[0])}};")
    call_names.append("set_value")
    rename = prop.get("rename", "")
    pascal = f"Set{to_pascal_case(rename if rename else prop.get("name", "_"))}"
    lines.append(f"receiver->{pascal}({", ".join(call_names)});")
    return "\n".join(lines)

# need: 生成binding回调
def gen_binding_callbacks(defn: InterfaceDef) -> str:
    class_name = defn.class_name
    parts = []

    # 生成构造函数回调
    if not defn.iface.get("LegacyNoInterfaceObject", False) and not defn.constructor.get("Illegal", False):
        require_args, option_args = get_args_cpp_type(defn.constructor.get("args", []))
        check_block = gen_check_require_args(require_args)
        call_block = _make_construct_call(defn, defn.constructor, require_args, option_args)
        parts.append(CONSTRUCT_WITH_ARGS.format(
            class_name=class_name, check_block=check_block,
            call_block=call_block))
        defn.ref_table.append(f"reinterpret_cast<intptr_t>({class_name}ConstructCallback)")

    # 生成属性访问器getter/setter回调
    for prop in defn.attributes:
        pascal = to_pascal_case(prop["name"])
        call_block = _make_getter_call(prop)
        parts.append(ATTR_GETTER.format(
            class_name=class_name,
            PascalProp=pascal,
            call_block=call_block,
        ))
        defn.ref_table.append(f"reinterpret_cast<intptr_t>({class_name}{pascal}AttributeGetterCallback)")
        if not prop.get("readonly", False):
            idl = prop.get("return", "undefined")
            return_type = {"idl": idl, "cpp": get_type_cpp(idl),
                           "nullable_arg": is_nullable_arg_type(idl)}
            check_block = gen_check_require_args([return_type])
            call_block= _make_setter_call(prop)
            parts.append(ATTR_SETTER.format(
                class_name=class_name,
                PascalProp=pascal,
                check_block=check_block,
                call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>({class_name}{pascal}AttributeSetterCallback)")

    # 生成操作回调
    for prop in defn.operations:
        pascal = to_pascal_case(prop["name"])
        pascal = f"Static{pascal}" if prop.get("static", False) else pascal
        require_args, option_args = get_args_cpp_type(prop.get("args", []))
        check_block = gen_check_require_args(require_args)
        call_block =  _make_operation_call(defn, prop, require_args, option_args)
        parts.append(OPERATION.format(
            class_name=class_name,
            PascalProp=pascal,
            check_block=check_block,
            call_block=call_block,
        ))
        defn.ref_table.append(f"reinterpret_cast<intptr_t>({class_name}{pascal}OperationCallback)")
    
    # 拦截器回调
    for prop in defn.handlers:
        if prop.get("name") == "getter" and prop.get("type") == "string":
            call_block = gen_getter_call_block(prop)
            parts.append(NAMED_GETTER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertyGetterCallback)")
        if prop.get("name") == "getter" and prop.get("type") == "uint32":
            call_block = gen_getter_call_block(prop)
            parts.append(INDEXED_GETTER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertyGetterCallback)")

        if prop.get("name") == "setter" and prop.get("type") == "string":
            call_block = gen_setter_call_block(prop)
            parts.append(NAMED_SETTER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertySetterCallback)")
        if prop.get("name") == "setter" and prop.get("type") == "uint32":
            call_block = gen_setter_call_block(prop)
            parts.append(INDEXED_SETTER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertySetterCallback)")

        if prop.get("name") == "deleter" and prop.get("type") == "string":
            call_block = gen_deteler_call_block(prop)
            parts.append(NAMED_DELETER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertyDeleterCallback)")
        if prop.get("name") == "deleter" and prop.get("type") == "uint32":
            call_block = gen_deteler_call_block(prop)
            parts.append(INDEXED_DELETER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertyDeleterCallback)")

        if prop.get("name") == "query" and prop.get("type") == "string":
            call_block = gen_query_call_block(prop)
            parts.append(NAMED_QUERY_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertyQueryCallback)")
        if prop.get("name") == "query" and prop.get("type") == "uint32":
            call_block = gen_query_call_block(prop)
            parts.append(INDEXED_QUERY_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertyQueryCallback)")
        
        if prop.get("name") == "enumerator" and prop.get("type") == "string":
            call_block = gen_enumerator_call_block(prop)
            parts.append(NAMED_ENUMERATOR_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertyEnumeratorCallback)")
        if prop.get("name") == "enumerator" and prop.get("type") == "uint32":
            call_block = gen_enumerator_call_block(prop)
            parts.append(INDEXED_ENUMERATOR_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertyEnumeratorCallback)")

        if prop.get("name") == "definer" and prop.get("type") == "string":
            call_block = gen_definer_call_block(prop)
            parts.append(NAMED_DEFINER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertyDefinerCallback)")
        if prop.get("name") == "definer" and prop.get("type") == "uint32":
            call_block = gen_definer_call_block(prop)
            parts.append(INDEXED_DEFINER_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertyDefinerCallback)")

        if prop.get("name") == "descriptor" and prop.get("type") == "string":
            call_block = gen_descriptor_call_block(defn, prop)
            parts.append(NAMED_DESCRIPTOR_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::NamedPropertyDescriptorCallback)")
        if prop.get("name") == "descriptor" and prop.get("type") == "uint32":
            call_block = gen_descriptor_call_block(defn, prop)
            parts.append(INDEXED_DESCRIPTOR_CALLBACK.format(
                class_name=class_name, call_block=call_block,
            ))
            defn.ref_table.append(f"reinterpret_cast<intptr_t>(V8{class_name}::IndexedPropertyDescriptorCallback)")

    # 需要暴露的对象回调（由各接口的 "Exposed" 规则自动收集）
    for exposed_name, exposed_class in g_exposed_constructs.get(defn.name, []):
        parts.append(EXPOSED_CONSTRUCT.format(type_name=exposed_class))
        defn.ref_table.append("reinterpret_cast<intptr_t>(%sExposedConstructCallback)" % exposed_class)
    return "\n".join(parts)

def gen_getter_call_block(prop: map) -> str:
    lines = []
    call_names = []
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};")
        lines.append("embd::ScriptState* script_state{embd::ScriptState::From(isolate, current_context)};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    call_names.append("property")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Getter({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return v8::Intercepted::kYes;}}")
    lines.append(f"if (!result.ok()) {{ return v8::Intercepted::kNo; }}")
    if prop.get("return", "") == "string":
        lines.append(f"if (result.value().IsNull()) {{ return v8::Intercepted::kNo; }}")
    if not is_base_idl_type(prop.get("return", "")):
        lines.append(f"if (!result.value()) {{ return v8::Intercepted::kNo; }}")
    lines.append(f"embd::V8SetReturnValue(info, result.value());")
    lines.append(f"return v8::Intercepted::kYes;")
    return "\n".join(lines)

def gen_setter_call_block(prop: map) -> str:
    lines = []
    call_names = []
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append(f"v8::Local<v8::Context> current_context{{isolate->GetCurrentContext()}};")
        lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::From(isolate, current_context)}};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    if prop.get("type") == "string":
        lines.append(f"embd::String property{{embd::V8GetArgValue<embd::String>(info, v8_property_name)}};")
    call_names.append("property")
    set_type = get_args_cpp_type([prop.get("arg", "")])[0][0]
    set_item = ("Nullable" if set_type.get("nullable_arg", False) else "")
    lines.append(f"if (!embd::CheckArg<embd::{set_item}ArgItem<{set_type["cpp"]}>>(isolate, v8_property_value)) {{ return v8::Intercepted::kYes; }}")
    lines.append(f"auto&& value{{embd::V8GetArgValue<{set_type["cpp"]}>(info, v8_property_value)}};")
    call_names.append("value")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Setter({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return v8::Intercepted::kYes;}}")
    lines.append(f"if (result.ok()) {{\nreturn v8::Intercepted::kYes;\n}}")
    return "\n".join(lines)

def gen_deteler_call_block(prop: map) -> str:
    lines = []
    call_names = []
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append(f"v8::Local<v8::Context> current_context{{isolate->GetCurrentContext()}};")
        lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::From(isolate, current_context)}};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    if prop.get("type") == "string":
        lines.append(f"embd::String property{{embd::V8GetArgValue<embd::String>(info, v8_property_name)}};")
    call_names.append("property")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Deleter({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return v8::Intercepted::kYes;}}")
    lines.append(f"if (result.ok()) {{\nembd::V8SetReturnValue(info, result.value());\nreturn v8::Intercepted::kYes;\n}}")
    return "\n".join(lines)

def gen_definer_call_block(prop: map) -> str:
    lines = []
    call_names = []
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append(f"v8::Local<v8::Context> current_context{{isolate->GetCurrentContext()}};")
        lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::From(isolate, current_context)}};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    if prop.get("type") == "string":
        lines.append(f"embd::String property{{embd::V8GetArgValue<embd::String>(info, v8_property_name)}};")
    call_names.append("property")
    call_names.append("v8_property_desc")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Definer({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return v8::Intercepted::kYes;}}")
    lines.append(f"if (result.ok()) {{\nembd::V8SetReturnValue(info, result.value());\nreturn v8::Intercepted::kYes;\n}}")
    return "\n".join(lines)

def gen_query_call_block(prop: map) -> str:
    lines = []
    call_names = []
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append(f"v8::Local<v8::Context> current_context{{isolate->GetCurrentContext()}};")
        lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::From(isolate, current_context)}};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    if prop.get("type") == "string":
        lines.append(f"embd::String property{{embd::V8GetArgValue<embd::String>(info, v8_property_name)}};")
    call_names.append("property")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Query({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return v8::Intercepted::kYes;}}")
    lines.append(f"if (result.ok()) {{\nembd::V8SetReturnValue(info, static_cast<uint32_t>(result.value()));\nreturn v8::Intercepted::kYes;\n}}")
    return "\n".join(lines)

def gen_enumerator_call_block(prop: map) -> str:
    lines = []
    call_names = []
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append(f"v8::Local<v8::Context> current_context{{isolate->GetCurrentContext()}};")
        lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::From(isolate, current_context)}};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Enumerator({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return;}}")
    lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::ForRelevantRealm(isolate, v8_receiver)}};")
    lines.append(f"embd::V8SetReturnValue(info, embd::ToV8Traits<std::vector<{'embd::String' if prop.get("type") == "string" else 'uint32_t'}>>::ToV8(script_state, result).As<v8::Array>());")
    return "\n".join(lines)

def gen_descriptor_call_block(defn: InterfaceDef, prop: map) -> str:
    class_name = defn.class_name
    lines = []
    call_names = []
    if prop.get("type") == "string":
        lines.append("v8::Local<v8::Context> current_context{isolate->GetCurrentContext()};")
        lines.append(f"if (v8_receiver->GetRealNamedPropertyAttributesInPrototypeChain(current_context, v8_property_name).IsJust()) {{ return v8::Intercepted::kNo; }}")
        lines.append(f"auto intercepted{{V8{class_name}::NamedPropertyGetterCallback(v8_property_name, info)}};")
        lines.append(f"if (intercepted == v8::Intercepted::kNo) {{ return v8::Intercepted::kNo; }}")
    has_exception = prop.get("ExceptionState", False)
    if prop.get("ScriptState", False):
        lines.append(f"v8::Local<v8::Context> current_context{{isolate->GetCurrentContext()}};")
        lines.append(f"embd::ScriptState* script_state{{embd::ScriptState::From(isolate, current_context)}};")
        call_names.append("script_state")
    if has_exception:
        lines.append("embd::ExceptionState exception_state{info.GetIsolate()};")
        call_names.append("exception_state")
    if prop.get("type") == "string":
        lines.append(f"embd::String property{{embd::V8GetArgValue<embd::String>(info, v8_property_name)}};")
    call_names.append("property")
    lines.append(f"{class_name}* receiver{{V8{class_name}::ToWrappableUnsafe(isolate, v8_receiver)}};")
    lines.append(f"auto&& result{{receiver->{handler_name(prop.get("type"))}Descriptor({', '.join(call_names)})}};")
    if has_exception:
        lines.append(f"if (exception_state.HadException()) [[unlikely]] {{ return v8::Intercepted::kYes;}}")
    lines.append("if (result.ok()) {")
    lines.append("v8::Local<v8::Value> v8_value{info.GetReturnValue().Get()};")
    lines.append("v8::PropertyDescriptor desc(v8_value, /*writable=*/result.value().writable);")
    lines.append("desc.set_enumerable(result.value().enumerable);")
    lines.append("desc.set_configurable(result.value().configurable);")
    lines.append("embd::V8SetReturnValue(info, desc);")
    lines.append("return v8::Intercepted::kYes;\n}")
    return "\n".join(lines)

def _get_v8_properties(prop: map) -> str:
    v8_properties = []
    if prop.get("readonly", False):
        v8_properties.append("v8::PropertyAttribute::ReadOnly")
    if prop.get("unenumerable", False):
        v8_properties.append("v8::PropertyAttribute::DontEnum")
    return f"static_cast<v8::PropertyAttribute>({'|'.join(v8_properties) if len(v8_properties) else "v8::PropertyAttribute::None"})"

def _gen_handler(defn: InterfaceDef) -> str:
    class_name = defn.class_name
    named_callbacks = [ "nullptr,", "nullptr,", "nullptr,", "nullptr,", "nullptr,", "nullptr,", "nullptr,", ]
    has_handle = False
    for prop in defn.handlers:
        has_handle = True
        if prop.get("name") == "getter" and prop.get("type") == "string":
            named_callbacks[0] = f"{defn.namespace}::V8{class_name}::NamedPropertyGetterCallback,"
            continue
        if prop.get("name") == "setter" and prop.get("type") == "string":
            named_callbacks[1] = f"{defn.namespace}::V8{class_name}::NamedPropertySetterCallback,"
            continue
        if prop.get("name") == "query" and prop.get("type") == "string":
            named_callbacks[2] = f"{defn.namespace}::V8{class_name}::NamedPropertyQueryCallback,"
            continue
        if prop.get("name") == "deleter" and prop.get("type") == "string":
            named_callbacks[3] = f"{defn.namespace}::V8{class_name}::NamedPropertyDeleterCallback,"
            continue
        if prop.get("name") == "enumerator" and prop.get("type") == "string":
            named_callbacks[4] = f"{defn.namespace}::V8{class_name}::NamedPropertyEnumeratorCallback,"
            continue
        if prop.get("name") == "definer" and prop.get("type") == "string":
            named_callbacks[5] = f"{defn.namespace}::V8{class_name}::NamedPropertyDefinerCallback,"
            continue
        if prop.get("name") == "descriptor" and prop.get("type") == "string":
            named_callbacks[6] = f"{defn.namespace}::V8{class_name}::NamedPropertyDescriptorCallback,"
            continue
    named_code = NAMED_HANDLER_TEMPLATE.format(
        callbacks="\n".join(named_callbacks),
        flags="v8::PropertyHandlerFlags::kNone",
    ) if has_handle else ""

    indexed_callbacks = [ "nullptr,", "nullptr,", "nullptr,", "nullptr,", "nullptr,", "nullptr,", "nullptr,", ]
    has_handle = False
    for prop in defn.handlers:
        has_handle = True
        if prop.get("name") == "getter" and prop.get("type") == "uint32":
            indexed_callbacks[0] = f"{defn.namespace}::V8{class_name}::IndexedPropertyGetterCallback,"
            continue
        if prop.get("name") == "setter" and prop.get("type") == "uint32":
            indexed_callbacks[1] = f"{defn.namespace}::V8{class_name}::IndexedPropertySetterCallback,"
            continue
        if prop.get("name") == "query" and prop.get("type") == "uint32":
            indexed_callbacks[2] = f"{defn.namespace}::V8{class_name}::IndexedPropertyQueryCallback,"
            continue
        if prop.get("name") == "deleter" and prop.get("type") == "uint32":
            indexed_callbacks[3] = f"{defn.namespace}::V8{class_name}::IndexedPropertyDeleterCallback,"
            continue
        if prop.get("name") == "enumerator" and prop.get("type") == "uint32":
            indexed_callbacks[4] = f"{defn.namespace}::V8{class_name}::IndexedPropertyEnumeratorCallback,"
            continue
        if prop.get("name") == "definer" and prop.get("type") == "uint32":
            indexed_callbacks[5] = f"{defn.namespace}::V8{class_name}::IndexedPropertyDefinerCallback,"
            continue
        if prop.get("name") == "descriptor" and prop.get("type") == "uint32":
            indexed_callbacks[6] = f"{defn.namespace}::V8{class_name}::IndexedPropertyDescriptorCallback,"
            continue
    indexed_code = INDEXED_HANDLER_TEMPLATE.format(
        callbacks="\n".join(indexed_callbacks),
        flags="v8::PropertyHandlerFlags::kNone",
    ) if has_handle else ""
    return named_code, indexed_code

def _get_install_place(prop: dict):
    install_place = []
    if prop.get("kInstance", False):
        install_place.append("embd::Dependence::kInstance")
    if prop.get("kPrototype", False):
        install_place.append("embd::Dependence::kPrototype")
    if prop.get("kInterface", False):
        install_place.append("embd::Dependence::kConstruct")
    if len(install_place) == 0:
        install_place = [ "embd::Dependence::kPrototype" ]
    return install_place

def _get_operation_install_place(prop: dict):
    install_place = []
    if prop.get("kInstance", False):
        install_place.append("embd::Dependence::kInstance")
    if prop.get("kPrototype", False):
        install_place.append("embd::Dependence::kPrototype")
    if prop.get("kInterface", False):
        install_place.append("embd::Dependence::kConstruct")
    if len(install_place) == 0:
        install_place = [ "embd::Dependence::kPrototype" ]
    if prop.get("static", False):
        install_place = [ "embd::Dependence::kConstruct" ]
    return install_place

def _gen_install_template(defn: InterfaceDef) -> str:
    class_name = defn.class_name
    ctor_setup = ""
    parent_template = PARENT_TEMPLATE if defn.parent else PARENT_EMPTY_TEMPLATE

    # ── Constructor ──
    if not defn.iface.get("LegacyNoInterfaceObject", False) and not defn.constructor.get("Illegal", False):
        ctor_args, _ = get_args_cpp_type(defn.constructor.get("args", []))
        ctor_setup = (
            f"interface_function_template->SetCallHandler("
            f"{class_name}ConstructCallback);\n"
            f"interface_function_template->SetLength({len(ctor_args)});\n"
        )
        if class_name == "DOMException":
            ctor_setup = (
                f"//#ifndef ADDON\n"
                f"interface_function_template->SetInterfaceName(embd::V8String(isolate, \"DOMException\"));\n"
                f"interface_function_template->SetExceptionContext(v8::ExceptionContext::kConstructor);\n"
                f"//#endif\n"
                f"{{\n"
                f"  v8::Local<v8::FunctionTemplate> intrinsic_error_prototype_interface_template =\n"
                f"      v8::FunctionTemplate::New(isolate, nullptr, v8::Local<v8::Value>(),\n"
                f"                                  v8::Local<v8::Signature>(), 0,\n"
                f"                                  v8::ConstructorBehavior::kThrow);\n"
                f"  intrinsic_error_prototype_interface_template->SetIntrinsicDataProperty(\n"
                f"      embd::V8AtomicString(isolate, \"prototype\"), v8::kErrorPrototype);\n"
                f"  interface_function_template->Inherit(\n"
                f"      intrinsic_error_prototype_interface_template);\n"
                f"}}\n"
            )

    # ── Constants ──
    constants_lines = []
    for prop in defn.constants:
        pascal = to_pascal_case(prop["name"])
        value = prop.get("value", 0)
        install_place = _get_install_place(prop)
        constants_lines.append(
            f"{{\"{prop["name"]}\", {value}, {" | ".join(install_place)}}},"
        )
    install_constants = ""
    if constants_lines:
        install_constants = (
            f"constexpr embd::ConstantsConfig constants[]{{\n{"\n".join(constants_lines)}\n}};\n"
            "embd::InstallConstants(isolate, interface_template, signature, constants);"
        )

    # ── Attributes ──
    attr_lines = []
    for prop in defn.attributes:
        pascal = to_pascal_case(prop["name"])
        setter_name = f"{class_name}{pascal}AttributeSetterCallback" if not prop.get("readonly", False) else "nullptr"
        v8_properties = _get_v8_properties(prop)
        install_place = _get_install_place(prop)
        attr_lines.append(
            f"{{\"{prop["name"]}\", {class_name}{pascal}AttributeGetterCallback, {setter_name},\n"
            f"{v8_properties}, {" | ".join(install_place)}}},"
        )
    install_attrs = ""
    if attr_lines:
        install_attrs = (
            f"constexpr embd::AttributeConfig attrs[]{{\n{"\n".join(attr_lines)}\n}};\n"
            "embd::InstallAttributes(isolate, interface_template, signature, attrs);"
        )

    # ── Operations ──
    op_lines = []
    for prop in defn.operations:
        pascal = to_pascal_case(prop["name"])
        pascal = f"Static{pascal}" if prop.get("static", False) else pascal
        length = len(get_args_cpp_type(prop.get("args", []))[0])
        v8_properties = _get_v8_properties(prop)
        install_place = _get_operation_install_place(prop)
        op_lines.append(
            f"{{\"{prop["name"]}\", {length}, {class_name}{pascal}OperationCallback, "
            f"{v8_properties}, {" | ".join(install_place)}}},"
        )
    install_ops = ""
    if op_lines:
        install_ops = (
            f"constexpr embd::OperationConfig operas[]{{\n{"\n".join(op_lines)}\n}};\n"
            "embd::InstallOperations(isolate, interface_template, signature, operas);"
        )

    # ── Exposed constructs（由各接口的 "Exposed" 规则自动收集）──
    ec_lines = []
    for exposed_name, exposed_class in g_exposed_constructs.get(defn.name, []):
        ec_lines.append(
            '{"%s", %sExposedConstructCallback, embd::Dependence::kInstance},'
            % (exposed_name, exposed_class)
        )
    install_exposed = ""
    if ec_lines:
        install_exposed = (
            "constexpr embd::ExposedConstructConfig exposedConstructs[]{\n%s\n};\n"
            "embd::InstallExposedConstructs(isolate, interface_template,exposedConstructs);"
            % "\n".join(ec_lines)
        )

    signature = ""
    if install_constants or install_attrs or install_ops or install_exposed:
        signature = f"const v8::Local<v8::Signature> signature{{v8::Local<v8::Signature>::Cast(interface_template)}};"

    named_handler_code, indexed_handler_code = _gen_handler(defn)
    return INSTALL_TEMPLATE.format(
        class_name=class_name,
        parent_template=parent_template,
        ctor_setup=ctor_setup,
        named_handler=named_handler_code,
        indexed_handler=indexed_handler_code,
        signature = signature,
        install_constants=install_constants,
        install_attrs=install_attrs,
        install_ops=install_ops,
        install_exposed=install_exposed,
    )

def _gen_install_context(defn: InterfaceDef) -> str:
    class_name = defn.class_name
    parent_template = ""
    install_bodys = []
    parent_template = PARENT_TEMPLATE if defn.parent else PARENT_EMPTY_TEMPLATE

    if defn.iface.get("LegacyNoInterfaceObject", False):
        install_bodys.append("""  prototype_object
      ->Delete(context, embd::V8AtomicString(isolate, "constructor"))
      .ToChecked();""")

    return INSTALL_CONTEXT.format(
        class_name=class_name,
        parent_template=parent_template,
        install_body="\n".join(install_bodys)
    )

def _gen_ref_table(defn: InterfaceDef) -> str:
    class_name = defn.class_name
    defn.ref_table.insert(0, f"reinterpret_cast<intptr_t>(V8{class_name}::GetWrapperTypeInfo())")
    table_body = ",\n".join(defn.ref_table)
    return REF_TABLE.format(class_name=class_name, table_body=table_body)

# ──────────────────────────────────────────────────────────────────────
# Main
# ──────────────────────────────────────────────────────────────────────
def main():
    parser = argparse.ArgumentParser(
        description="Generate V8 bridge C++ code from a single JSON interface definition"
    )
    parser.add_argument(
        "--input",
        help="Path to a single .json interface definition file")
    parser.add_argument(
        "--root-dir", "-i",
        help="Output directory for generated files. "
                "When specified, v8_ includes use bare filenames for build-dir resolution.")
    parser.add_argument(
        "--output-dir", "-o",
        help="Output directory for generated files. "
             "When specified, v8_ includes use bare filenames for build-dir resolution.")
    parser.add_argument(
            "--gen-info-file", action="store_true",
            help="Generated interface files")
    parser.add_argument(
        "--dry-run", action="store_true",
        help="Print generated code without writing files")
    args = parser.parse_args()

    # .json 文件所在的根目录
    if args.root_dir:
        root_dir = Path(args.root_dir).resolve()
    else:
        raise ValueError("buidl json interface root dir can not be null.")
    # 生成源文件所在目录
    if args.output_dir:
        out_dir = Path(args.output_dir).resolve()
    else:
        raise ValueError("buidl json interface out dir can not be null.")

    # 构建接口名→文件名stem映射
    # 指定 --output-dir 时缓存写入输出目录 (v8_bindings), 实现跨文件共享和持久化;
    # 未指定时默认写入脚本旁 .cache/, 不影响源码目录.
    global g_name_map
    g_name_map = build_name_map(root_dir, out_dir)
    if args.gen_info_file:
        return

    input_path = Path(args.input).resolve()
    if not input_path.exists():
        print(f"Error: not found: {input_path}", file=sys.stderr)
        sys.exit(1)

    if input_path.is_file():
        json_paths = [input_path]
    else:
        json_paths = sorted(input_path.rglob("*.json"))
    if not json_paths:
        print("No .json files found", file=sys.stderr)
        sys.exit(1)

    for json_path in json_paths:
        # 解析单个 JSON 文件
        try:
            raw = json5.loads(json_path.read_text(encoding="utf-8"))
            defn = InterfaceDef(raw)
        except Exception as e:
            print(f"Error: failed to parse {input_path}: {e}", file=sys.stderr)
            sys.exit(1)

        name_lower = get_name_lowercase(defn.name, defn.class_name)
        h_path = out_dir / f"v8_{name_lower}.h"
        cpp_path = out_dir / f"v8_{name_lower}.cpp"

        # 生成 V8 桥接代码
        header_code = generate_v8_bindings_header(defn)
        source_code = generate_v8_bindings_source(defn)
        for struct in defn.structs:
            struct_name = struct.get("name", "")
            lowercase_name = get_name_lowercase(struct_name, "")
            struct_header_code = generate_struct_header(defn, struct)
            (out_dir / f"{lowercase_name}.h").write_text(struct_header_code, encoding="utf-8")
            struct_cpp_code = generate_struct_source(defn, struct)
            (out_dir / f"{lowercase_name}.cpp").write_text(struct_cpp_code, encoding="utf-8")

        if args.dry_run:
            print(f"=== Would write: {h_path} ===")
            print(header_code)
            print(f"\n=== Would write: {cpp_path} ===")
            print(source_code)
        else:
            out_dir.mkdir(parents=True, exist_ok=True)
            h_path.write_text(header_code, encoding="utf-8")
            cpp_path.write_text(source_code, encoding="utf-8")

if __name__ == "__main__":
    main()
