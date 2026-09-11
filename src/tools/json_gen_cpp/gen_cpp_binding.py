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
INFO_GENERATOR_VERSION = "__generator_version__"

# 名字映射的生成器版本：映射内容的结构变化（新增条目种类、字段语义变化）时
# 递增，旧缓存自动重建 —— 否则仅 .json 文件未变时缓存会一直停留在旧结构
# （例如新增的 v8_union 联合类型条目缺失，生成代码就会用错依赖头）。
# 与 idl_gen_cpp 的 _GENERATOR_VERSION 各自独立维护。
_GENERATOR_VERSION = 2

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
            # 旧格式缓存（无暴露信息 / 文件快照 / 自动分配的 tag / 生成器版本不符）：重建。
            needs_rebuild = ("__exposed_constructs__" not in data
                             or data.get(INFO_FILES) != _json_file_snapshot(root_dir)
                             or data.get(INFO_GENERATOR_VERSION) != _GENERATOR_VERSION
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
            dictionaries = []
            for item in data.get("dictionaries", []):
                class_name = item.get("name", "")
                dictionaries.append(class_name)
                if class_name:
                    g_name_map[class_name] = {
                        "type": "v8_dictionary",
                        # 生成文件与类名带 V8 前缀(与接口桥接 v8_{name}.h/V8{Name}、
                        # 联合类型 v8_union_*.h/V8Union... 一致):
                        #   dictionary ResultOptional -> v8_result_optional.h + V8ResultOptional
                        "file_name": "v8_" + to_lowercase(class_name),
                        "class_name": "V8" + class_name,
                        "iface_name": class_name,
                    }
            # unions 段声明的联合类型: 以**别名**为键登记(同 idl 的 union typedef),
            # 其它定义可以直接把该别名当类型名("args": [ "HeadersInit" ])。
            declared_union_classes = set()
            for declaration in data.get("unions", []) or []:
                union_type = parse_union_declaration(declaration)
                name = union_declaration_name(declaration)
                if union_type is None or not name:
                    continue
                declared_union_classes.add(UnionClassName(union_type))
                g_name_map[name] = {
                    "type": "v8_union",
                    "file_name": UnionFileBase(union_type),
                    "class_name": UnionClassName(union_type),
                    "iface_name": name,
                }
            # 成员类型里的 "(A or B)"(匿名联合类型): 以类名为键登记(带 anonymous
            # 标记, 它不是别名)。xmake 规则据此把生成的 v8_union_*.cpp 加入编译;
            # 依赖头解析也用它。
            for union_type in _collect_union_types(data):
                union_class_name = UnionClassName(union_type)
                if union_class_name in g_name_map:
                    continue
                if union_class_name in declared_union_classes:
                    continue  # 已由 unions 段的别名登记
                g_name_map[union_class_name] = {
                    "type": "v8_union",
                    "file_name": UnionFileBase(union_type),
                    "class_name": union_class_name,
                    "iface_name": union_class_name,
                    "anonymous": True,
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
                    "dictionaries": dictionaries,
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
        data[INFO_GENERATOR_VERSION] = _GENERATOR_VERSION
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
        self.raw = data            # 原始 json 定义(联合类型收集等需要)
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

        self.dictionaries = data.get("dictionaries", [])
        # 联合类型声明(与 idl 的 typedef (A or B) Name 对应):
        #   "unions": [ { "name": "HeadersInit",
        #                 "members": [ "Request", "USVString" ] } ]
        # 生成的 union 头里写 `using {name} = V8Union...;`, 映射项以该名字为键。
        self.unions = data.get("unions", [])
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
        for dictionary in self.dictionaries:
            for item in dictionary.get("fields", []):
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

def _union_dependency_file_name(type_info) -> str:
    """字段类型里最内层联合类型的生成头文件名; 无联合类型时返回 ""。

    联合类型的文件名只由成员类型决定, 不依赖 interface_name_map.json, 因此
    字典字段的依赖头在缓存缺失时也能解析正确。
    """
    t = type_info
    while t is not None and t.kind in ("array", "promise", "function"):
        t = t.inner
    if t is not None and t.kind == "union":
        return UnionFileBase(t)
    return ""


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

def generate_dictionary_header(defn: InterfaceDef, dictionary: dict) -> str:
    """字典头文件。

    类名带 V8 前缀(dictionary ResultOptional -> class V8ResultOptional, 文件
    v8_result_optional.h), 与接口桥接/联合类型生成物一致。
    """
    class_name = "V8" + dictionary.get("name", "")
    deps_headers = []
    declaration_class = []
    properties = []
    for item in dictionary.get("fields", []):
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
            default_value = ""  # 接口/字典/联合类型成员没有可写死的默认值
        if absolute_type and not is_base_idl_type(absolute_type):
            # 对象类型字段(接口/字典/联合类型): 用生成类名前置声明 +
            # cppgc::Member 托管; 数组(vector)按值存放指针元素
            # (见 generate_dictionary_source 的依赖头)。
            storage_class = _storage_class_name(type_info)
            declaration_class.append(f"class {storage_class};")
            if is_array_type(property_type):
                cpp_type = f"std::vector<{storage_class}*>"
            else:
                cpp_type = f"cppgc::Member<{storage_class}>"
        properties.append(f"{cpp_type} {property_name}{f"{{{default_value}}}" if default_value else ""};")
    return cleanup_spacing(DICTIONARY_DATA_HEADER.format(
        namespace = defn.namespace,
        deps_headers = "\n".join(sorted(set(deps_headers))),
        class_name = class_name,
        declaration_class = "\n".join(sorted(set(declaration_class))),
        properties = "\n".join(properties),
    ))

def _dictionary_file_base(name: str) -> str:
    """字典生成文件的 basename(v8_{name_lower}, 经 interface_name_map 解析)。"""
    file_name = _union_name_map_entry(name).get("file_name")
    return file_name or ("v8_" + to_lowercase(name))


def _storage_class_name(type_info) -> str:
    """字段/成员存储用类名(最内层对象类型的生成类名)。

    dictionary -> V8{Name}; 联合类型 -> V8Union...(含 unions 段的别名);
    接口/回调 -> 它们的类名。类型名经 interface_name_map.json 解析, 因此
    前置声明用的是真实类名(别名不能前置声明)。
    """
    name = type_info.absolute_name()
    return _union_name_map_entry(name).get("class_name") or name


def generate_dictionary_source(defn: InterfaceDef, dictionary: dict) -> str:
    """字典源文件(类名 V8{Name}, 文件名 v8_{name_lower})。"""
    name = dictionary.get("name", "")
    class_name = "V8" + name
    deps_headers = [ "#include \"embedder/check_argument.h\"" ]
    init_properties = []
    fill_properties = []
    fill_values = []
    visitor_properties = []
    i = 0
    for item in dictionary.get("fields", []):
        property_name = item.get("name", "_")
        property_type = item.get("type", "undefined")
        type_info = IDLType(property_type)
        absolute_type = type_info.absolute_name()
        if absolute_type and not is_base_idl_type(absolute_type):
            # 自定义类型字段依赖其头文件; include 以绝对类型名为准
            # (支持可空 "Foo?" 与复合类型字段)。联合类型直接用生成的
            # v8_union_*.h(文件名只由成员类型决定, 不依赖 name map)。
            dep_file = (_union_dependency_file_name(type_info)
                        or get_name_lowercase(absolute_type, ""))
            deps_headers.append(f"#include \"{dep_file}.h\"")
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
    return cleanup_spacing(DICTIONARY_DATA_CPP.format(
        namespace = defn.namespace,
        class_name = class_name,
        low_class_name = _dictionary_file_base(name),
        deps_headers = "\n".join(sorted(set(deps_headers))),
        init_properties = "\n".join(init_properties),
        fill_properties = ", ".join(fill_properties),
        fill_values = ",\n".join(fill_values),
        visitor_properties = "\n".join(visitor_properties),
    ))


# ──────────────────────────────────────────────────────────────────────
# 联合类型 (union): v8_union_{members}.h / v8_union_{members}.cpp
#
# 与 idl 工具链一致: json 的 "(Request or USVString)" 与 idl/webidl 的
# (Request or USVString) 生成完全相同的联合类型类与文件(命名规则见
# type_map.UnionClassName / UnionFileBase, 模板见 code_template.UNION_*):
#
#   * 一个联合类型类 V8Union{A}Or{B}(可空时 ...OrNull), 持有其中一个成员值
#     (ContentType + cppgc::Member/值成员), Create/Check 实现 Web IDL 联合类型
#     转换算法(https://webidl.spec.whatwg.org/#es-union), ToV8 转回 JS 值;
#   * 类名/文件名只由成员类型决定: 直接写在成员上的 "(A or B)"(匿名)与
#     unions 段声明的命名联合类型共用同一个类与文件; 声明过的名字写成
#     `using {name} = V8Union...;` 并登记到 interface_name_map.json。
# ──────────────────────────────────────────────────────────────────────

# 联合类型转换算法(https://webidl.spec.whatwg.org/#es-union)的分支顺序:
# 成员按该步号派发, 声明顺序只决定 ContentType/访问器的顺序。字符串与 any
# 是兜底分支(任何值都能转换), 因此排在最后。
_UNION_MEMBER_STEPS = {
    "undefined": 10,
    "null": 20,
    "interface": 30,
    "observable_array": 40,
    "sequence": 40,
    "dictionary": 50,
    "record": 50,
    "object": 55,
    "promise": 55,
    "callback": 35,   # IsCallable(V)(Web IDL 联合转换 step 10, 在接口之后)
    "boolean": 60,
    "numeric": 70,
    "string": 80,
    "any": 80,
}


class UnionMember:
    """联合类型的一个成员: 存储/访问器/转换代码所需的全部信息。"""

    def __init__(self, name: str, kind: str):
        self.name = name                    # 'Request' / 'USVString' / 'Null'
        self.kind = kind
        self.idl_text = ""                  # 'Request' / 'array<DOMString>'
        self.content_type = "k" + name      # 'kRequest'
        self.var = "member_%s_" % to_lowercase(name)
        self.cpp_type = ""                  # 成员值类型(指针成员的 pointee 类型)
        self.storage_type = ""              # 成员变量声明类型
        self.is_gc = False                  # 存储为 cppgc::Member<T>(需要 Trace)
        self.move_effective = False         # 生成 const&/&& 构造与 Set 重载
        self.is_null = False                # 联合类型包含的 null 状态
        self.condition = None               # None = 兜底分支(总是匹配)
        self.conversion = ""                # 生成 blink_value 的 C++ 代码
        self.value_expr = "blink_value"     # 传给构造函数的表达式
        self.step = 0                       # 派发顺序(见 _UNION_MEMBER_STEPS)
        self.header_includes = set()        # 联合头文件需要的 include
        self.source_includes = set()        # 联合源文件需要的 include
        self.forward_decls = set()          # 联合头文件里的前置声明
        self.to_v8_type = ""                # ToV8Traits<...> 的类型参数
        self.trace = False                  # Trace() 中 visitor->Trace(member)
        self.clear = ""                     # Clear() 中的重置语句


class UnionDef:
    """一个联合类型: 成员 + 类名/文件名(全部由成员类型决定)。

    aliases: `using {别名} = V8Union...;` 的别名列表(unions 段声明的名字)。
    """

    def __init__(self, type_info, aliases=None):
        member_types, self.includes_null = FlattenUnionMembers(type_info)
        self.members = [_make_union_member(member) for member in member_types]
        if self.includes_null:
            self.members.append(_make_null_union_member())
        self.class_name = UnionClassName(type_info)
        self.file_base = UnionFileBase(type_info)
        self.idl_name = UnionIdlName(type_info)
        self.aliases = sorted(set(aliases or []))

    def DispatchMembers(self) -> list:
        """成员按 Web IDL 转换算法顺序排列(接口成员按继承深度从深到浅)。"""
        return sorted(self.members,
                      key=lambda member: (member.step,
                                          -_interface_depth(member.name)))


def _union_name_map_entry(name: str) -> dict:
    """interface_name_map.json 中某个名字的映射项(缺失时为空 dict)。"""
    entry = g_name_map.get(name)
    return entry if isinstance(entry, dict) else {}


def _resolve_typeref_class(name: str) -> str:
    """typeref 类型在生成代码里的 C++ 类名。

    字典生成物的类名带 V8 前缀(dictionary ResultOptional -> class
    V8ResultOptional), 因此生成代码里的 `ResultOptional` 解析成 `V8ResultOptional`;
    接口本身就以名字作为类名, 联合类型用声明的别名/生成类名, 都原样返回。
    """
    entry = _union_name_map_entry(name)
    if entry.get("type") == "v8_dictionary":
        return entry.get("class_name") or name
    return name


# 类型映射层按它把 typeref 解析成生成类名(见 type_map.ResolveTyperefClass)。
SetTyperefClassResolver(_resolve_typeref_class)


def union_alias_names(class_name: str, extra=()) -> list:
    """某个 union 类的全部别名(unions 段声明 + interface_name_map.json)。

    映射项里 `anonymous` 的条目是"匿名联合类型"(键 = 类名), 不是别名。
    """
    aliases = set(extra)
    for name, info in g_name_map.items():
        if not isinstance(info, dict) or info.get("type") != "v8_union":
            continue
        if info.get("anonymous") or info.get("class_name") != class_name:
            continue
        aliases.add(name)
    return sorted(alias for alias in aliases if alias)


def _interface_depth(interface_name: str) -> int:
    """接口在继承树中的深度(用于"更派生者优先"的派发顺序)。"""
    depth = 0
    name = interface_name
    seen = set()
    while name and name not in seen:
        seen.add(name)
        parent = _union_name_map_entry(name).get("parent")
        if not parent:
            return depth
        depth += 1
        name = parent
    return depth


def _union_dependency_includes(name: str):
    """typeref 成员的 (头文件声明, 源文件 include)。

    头文件一侧统一前置声明**生成类名**(字典 -> V8X, 联合类型 -> V8Union...);
    源文件一侧按 interface_name_map.json 的类型取实现头与 V8 桥接头。
    """
    info = _union_name_map_entry(name)
    file_name = info.get("file_name") or to_lowercase(name)
    class_name = info.get("class_name") or name
    name_type = info.get("type")
    sources = {f'#include "{file_name}.h"'}
    if name_type == "v8_interface":
        sources.add(f'#include "v8_{file_name}.h"')
    return {f"class {class_name};"}, sources


def _union_member_kind(type_info) -> str:
    """成员类型 -> 成员种类(决定存储/检查/转换代码)。"""
    if type_info.kind == "typeref":
        name_type = _union_name_map_entry(type_info.name).get("type")
        if name_type == "v8_dictionary":
            return "dictionary"
        if name_type == "v8_union":
            return "union"
        return "interface"
    if type_info.kind == "base":
        if is_string_base_type(type_info.name):
            return "string"
        if type_info.name == "boolean":
            return "boolean"
        if type_info.name in UNION_NUMERIC_TYPE_NAMES:
            return "numeric"
        if type_info.name == "object":
            return "object"
        if type_info.name == "undefined":
            return "undefined"
        if type_info.name == "null":
            return "null"
        return "any"  # 未识别的基础类型按 any 处理(不丢值)
    if type_info.kind == "array":
        return "sequence"
    if type_info.kind == "promise":
        return "promise"
    if type_info.kind == "function":
        return "callback"
    return "any"


def _union_element_header_includes(element) -> set:
    """数组元素类型在联合头文件里需要的 include。"""
    if element is None:
        return set()
    if element.kind == "base":
        if is_string_base_type(element.name):
            return {'#include "embedder/emb_string.h"'}
        if element.name in ("any", "object", "null"):
            return {'#include "embedder/script_value.h"'}
        if element.name == "undefined":
            return {'#include "embedder/v8_traits.h"'}
        return set()
    if element.kind == "array":
        return {"#include <vector>"} | _union_element_header_includes(element.inner)
    if element.kind in ("promise", "function"):
        return {'#include "embedder/script_value.h"'}
    return set()


def _make_union_member(type_info) -> UnionMember:
    """一个类型表达式 -> UnionMember(存储/检查/转换代码)。"""
    name = UnionMemberName(type_info)
    kind = _union_member_kind(type_info)
    member = UnionMember(name, kind)
    member.idl_text = UnionMemberIdlText(type_info)
    member.step = _UNION_MEMBER_STEPS.get(kind, 80)

    if kind == "interface":
        class_name = _union_name_map_entry(type_info.name).get("class_name") \
            or type_info.name
        member.cpp_type = class_name
        member.storage_type = f"cppgc::Member<{class_name}>"
        member.is_gc = True
        member.trace = True
        member.clear = f"{member.var}.Clear();"
        member.condition = f"V8{class_name}::HasInstance(isolate, v8_value)"
        member.conversion = (f"auto&& blink_value{{V8{class_name}::ToWrappableUnsafe(\n"
                             f"        isolate, v8_value.As<v8::Object>())}};")
        member.to_v8_type = class_name
        header, source = _union_dependency_includes(type_info.name)
        member.forward_decls |= header
        member.source_includes |= source
    elif kind in ("dictionary", "union"):
        # 字典字段 / 另一个联合类型(两者都是生成的普通类, 用生成类名存储)
        member_class = _storage_class_name(type_info)
        member.cpp_type = member_class
        member.storage_type = f"cppgc::Member<{member_class}>"
        member.is_gc = True
        member.trace = True
        member.clear = f"{member.var}.Clear();"
        if kind == "union":
            member.condition = f"{member_class}::Check(isolate, v8_value)"
        else:
            member.condition = "v8_value->IsObject()"
        member.conversion = (f"auto&& blink_value{{embd::V8GetArgValue<{member_class}>(\n"
                             f"        isolate, v8_value)}};")
        member.to_v8_type = member_class
        header, source = _union_dependency_includes(type_info.name)
        member.forward_decls |= header
        member.source_includes |= source
    elif kind == "callback":
        # function<OnCallback>: IsCallable(V)(联合转换 step 10),
        # 值与接口成员一样按 cppgc::Member 托管。
        class_name = type_info.inner.name if type_info.inner else type_info.name
        member.cpp_type = class_name
        member.storage_type = f"cppgc::Member<{class_name}>"
        member.is_gc = True
        member.trace = True
        member.clear = f"{member.var}.Clear();"
        member.condition = "v8_value->IsFunction()"
        member.conversion = (f"auto&& blink_value{{embd::V8GetArgValue<{class_name}>(\n"
                             f"        isolate, v8_value)}};")
        member.to_v8_type = class_name
        header, source = _union_dependency_includes(class_name)
        member.forward_decls |= header
        member.source_includes |= source
    elif kind == "sequence":
        cpp_type = type_info.cpp_type()  # std::vector<T> / std::vector<T*>
        member.cpp_type = cpp_type
        member.storage_type = cpp_type
        member.move_effective = True
        member.condition = "v8_value->IsArray()"
        member.conversion = (f"auto&& blink_value{{embd::V8GetArgValue<{cpp_type}>(\n"
                             f"        isolate, v8_value)}};")
        member.to_v8_type = cpp_type
        member.header_includes.add("#include <vector>")
        element = type_info.inner
        if element is not None:
            member.header_includes |= _union_element_header_includes(element)
            if element.kind in ("typeref", "union"):
                header, source = _union_dependency_includes(
                    UnionClassName(element) if element.kind == "union"
                    else element.name)
                member.forward_decls |= header
                member.source_includes |= source
    elif kind == "string":
        member.cpp_type = "embd::String"
        member.storage_type = "embd::String"
        member.move_effective = True
        member.condition = None  # 兜底分支: 任何值都可 ToString
        member.conversion = ("auto&& blink_value{embd::V8GetArgValue<embd::String>(\n"
                             "        isolate, v8_value)};")
        member.value_expr = "std::move(blink_value)"
        member.to_v8_type = "embd::String"
        member.header_includes.add('#include "embedder/emb_string.h"')
        member.clear = f"{member.var} = embd::String();"
    elif kind in ("numeric", "boolean"):
        cpp_type = get_cpp_type_by_idl(type_info.name)
        member.cpp_type = cpp_type
        member.storage_type = cpp_type
        member.condition = ("v8_value->IsNumber()" if kind == "numeric"
                            else "v8_value->IsBoolean()")
        member.conversion = (f"auto&& blink_value{{embd::V8GetArgValue<{cpp_type}>(\n"
                             f"        isolate, v8_value)}};")
        member.to_v8_type = cpp_type
    elif kind == "undefined":
        member.cpp_type = "embd::JSUndefined"
        member.storage_type = "embd::JSUndefined"
        member.condition = "v8_value->IsUndefined()"
        member.conversion = ("auto&& blink_value{embd::V8GetArgValue<"
                             "embd::JSUndefined>(isolate, v8_value)};")
        member.to_v8_type = "embd::JSUndefined"
        member.header_includes.add('#include "embedder/v8_traits.h"')
    else:
        # any / object / promise: 统一用 embd::ScriptValue 承载, 对象类成员
        # 保留 IsObject() 检查(any 是兜底分支)。
        member.cpp_type = "embd::ScriptValue"
        member.storage_type = "embd::ScriptValue"
        member.condition = (None if kind == "any" else "v8_value->IsObject()")
        member.conversion = ("auto&& blink_value{embd::V8GetArgValue<"
                             "embd::ScriptValue>(isolate, v8_value)};")
        member.to_v8_type = "embd::ScriptValue"
        member.header_includes.add('#include "embedder/script_value.h"')
        member.clear = f"{member.var}.Clear();"

    member.header_includes.discard("")
    return member


def _make_null_union_member() -> UnionMember:
    """联合类型包含 null 时的 kNull 成员(仅谓词/ToV8, 无存储)。"""
    member = UnionMember("Null", "null")
    member.idl_text = "null"
    member.is_null = True
    member.cpp_type = "std::nullptr_t"
    member.condition = "v8_value->IsNullOrUndefined()"
    member.value_expr = ""
    member.step = _UNION_MEMBER_STEPS["null"]
    member.to_v8_type = "std::nullptr_t"
    return member


def _union_should_dispatch(member: UnionMember) -> bool:
    """无条件(兜底)成员必须是派发链的最后一个。"""
    return member.condition is None


def _content_type_ref(member: UnionMember) -> str:
    """成员枚举值的限定写法(enum class 的枚举量必须用枚举名限定)。"""
    return "ContentType::%s" % member.content_type


def _gen_union_create_body(union_def: UnionDef) -> str:
    """Create(): Web IDL 联合类型转换算法的派发链(不含异常分支)。"""
    class_name = union_def.class_name
    lines = []
    dispatch_members = union_def.DispatchMembers()
    has_last_resort = any(_union_should_dispatch(member)
                          for member in dispatch_members)
    for member in dispatch_members:
        if member.is_null:
            lines.append("  if (%s) {" % member.condition)
            lines.append("    return embd::MakeThreadCppgcObject<%s>(nullptr);"
                         % class_name)
            lines.append("  }")
            continue
        if member.condition:
            lines.append("  if (%s) {" % member.condition)
        else:
            # 兜底成员(字符串 / any): 任何值都可以转换。
            lines.append("  {")
        for line in member.conversion.split("\n"):
            lines.append("    " + line)
        value = ("std::move(blink_value)" if member.move_effective
                 else member.value_expr or "blink_value")
        lines.append("    return embd::MakeThreadCppgcObject<%s>(%s);"
                     % (class_name, value))
        lines.append("  }")
    if not has_last_resort:
        lines.append("  return nullptr;")
    return "\n".join(lines)


def _gen_union_check_body(union_def: UnionDef) -> str:
    """Check(): 与 Create 相同的谓词链, 兜底成员使结果恒为 true。"""
    conditions = [member.condition for member in union_def.DispatchMembers()]
    if any(condition is None for condition in conditions):
        return ("  // The union has a member type that accepts any value\n"
                "  // (string / any): every value matches.\n"
                "  return true;")
    lines = []
    seen = set()
    for condition in conditions:
        if condition in seen:
            continue
        seen.add(condition)
        lines.append("  if (%s) {" % condition)
        lines.append("    return true;")
        lines.append("  }")
    lines.append("  return false;")
    return "\n".join(lines)


def _union_needs_isolate(union_def: UnionDef) -> bool:
    """Check() 的谓词是否需要 isolate(HasInstance / 联合成员检查)。"""
    return "isolate" in _gen_union_check_body(union_def)


def _gen_union_check_def(union_def: UnionDef) -> str:
    """Check() 的定义(未使用 isolate 时不写形参名, 避免未使用告警)。"""
    class_name = union_def.class_name
    prefix = "bool %s::Check(" % class_name
    isolate_param = ("v8::Isolate* isolate, " if _union_needs_isolate(union_def)
                     else "v8::Isolate*, ")
    lines = [prefix + isolate_param,
             " " * len(prefix) + "v8::Local<v8::Value> v8_value) {"]
    lines.append(_gen_union_check_body(union_def))
    lines.append("}")
    return "\n".join(line.rstrip() for line in lines)


def _gen_union_constructor_decls(union_def: UnionDef) -> str:
    """成员构造函数声明(头文件)。"""
    lines = []
    for member in union_def.members:
        if member.is_null:
            lines.append("  explicit %s(std::nullptr_t) : content_type_(%s) {}"
                         % (union_def.class_name, _content_type_ref(member)))
        elif member.is_gc:
            lines.append("  explicit %s(%s* value)\n"
                         "      : content_type_(%s), %s(value) {\n"
                         "    BT_DCHECK(value);\n"
                         "  }"
                         % (union_def.class_name, member.cpp_type,
                            _content_type_ref(member), member.var))
        elif member.move_effective:
            lines.append("  explicit %s(const %s& value);\n"
                         "  explicit %s(%s&& value);"
                         % (union_def.class_name, member.cpp_type,
                            union_def.class_name, member.cpp_type))
        else:
            lines.append("  explicit %s(%s value)\n"
                         "      : content_type_(%s), %s(value) {}"
                         % (union_def.class_name, member.cpp_type,
                            _content_type_ref(member), member.var))
    return "\n\n".join(lines)


def _gen_union_accessor_decls(union_def: UnionDef) -> str:
    """成员访问器 Is/GetAs/Set 声明(头文件)。"""
    blocks = []
    for member in union_def.members:
        lines = ["  bool Is%s() const { return content_type_ == %s; }"
                 % (member.name, _content_type_ref(member))]
        if not member.is_null:
            if member.is_gc:
                lines.append("  %s* GetAs%s() const {\n"
                             "    BT_DCHECK_EQ(content_type_, %s);\n"
                             "    return %s.Get();\n"
                             "  }" % (member.cpp_type, member.name,
                                      _content_type_ref(member), member.var))
                lines.append("  void Set(%s* value) {\n"
                             "    BT_DCHECK(value);\n"
                             "    Clear();\n"
                             "    %s = value;\n"
                             "    content_type_ = %s;\n"
                             "  }" % (member.cpp_type, member.var,
                                      _content_type_ref(member)))
            else:
                # 字符串/数组等值成员以 const& 返回(避免拷贝), 其余按值返回。
                return_type = ("const %s&" % member.cpp_type
                               if member.move_effective else member.cpp_type)
                lines.append("  %s GetAs%s() const {\n"
                             "    BT_DCHECK_EQ(content_type_, %s);\n"
                             "    return %s;\n"
                             "  }" % (return_type, member.name,
                                      _content_type_ref(member), member.var))
                if member.move_effective:
                    lines.append("  void Set(const %s& value);\n"
                                 "  void Set(%s&& value);"
                                 % (member.cpp_type, member.cpp_type))
                else:
                    lines.append("  void Set(%s value) {\n"
                                 "    Clear();\n"
                                 "    %s = value;\n"
                                 "    content_type_ = %s;\n"
                                 "  }" % (member.cpp_type, member.var,
                                          _content_type_ref(member)))
        else:
            lines.append("  void Set(std::nullptr_t) {\n"
                         "    Clear();\n"
                         "    content_type_ = %s;\n"
                         "  }" % _content_type_ref(member))
        blocks.append("\n".join(lines))
    return "\n\n".join(blocks)


def _gen_union_member_vars(union_def: UnionDef) -> str:
    lines = []
    for member in union_def.members:
        if member.is_null:
            continue
        lines.append("  %s %s;" % (member.storage_type, member.var))
    return "\n".join(lines)


def _gen_union_constructor_defs(union_def: UnionDef) -> str:
    """move-effective 成员(const&/&&)的构造函数定义(源文件)。"""
    blocks = []
    for member in union_def.members:
        if member.is_null or member.is_gc or not member.move_effective:
            continue
        blocks.append("%s::%s(const %s& value)\n"
                      "    : content_type_(%s), %s(value) {}"
                      % (union_def.class_name, union_def.class_name,
                         member.cpp_type, _content_type_ref(member),
                         member.var))
        blocks.append("%s::%s(%s&& value)\n"
                      "    : content_type_(%s), %s(std::move(value)) {}"
                      % (union_def.class_name, union_def.class_name,
                         member.cpp_type, _content_type_ref(member),
                         member.var))
    return "\n\n".join(blocks)


def _gen_union_accessor_defs(union_def: UnionDef) -> str:
    """move-effective 成员的 Set 定义(源文件)。"""
    blocks = []
    for member in union_def.members:
        if member.is_null or member.is_gc or not member.move_effective:
            continue
        blocks.append("void %s::Set(const %s& value) {\n"
                      "  Clear();\n"
                      "  %s = value;\n"
                      "  content_type_ = %s;\n"
                      "}"
                      % (union_def.class_name, member.cpp_type, member.var,
                         _content_type_ref(member)))
        blocks.append("void %s::Set(%s&& value) {\n"
                      "  Clear();\n"
                      "  %s = std::move(value);\n"
                      "  content_type_ = %s;\n"
                      "}"
                      % (union_def.class_name, member.cpp_type, member.var,
                         _content_type_ref(member)))
    return "\n\n".join(blocks)


def _gen_union_to_v8_cases(union_def: UnionDef) -> str:
    """ToV8() 的 switch 分支。"""
    lines = []
    for member in union_def.members:
        if member.is_null:
            expression = "v8::Null(script_state->GetIsolate())"
        else:
            expression = ("embd::ToV8Traits<%s>::ToV8(script_state, %s)"
                          % (member.to_v8_type,
                             "%s.Get()" % member.var if member.is_gc
                             else member.var))
        lines.append("    case ContentType::%s:\n      return %s;"
                     % (member.content_type, expression))
    return "\n".join(lines)


def _gen_union_trace_body(union_def: UnionDef) -> str:
    lines = ["  visitor->Trace(%s);" % member.var
             for member in union_def.members if member.trace]
    lines.append("  embd::UnionBase::Trace(visitor);")
    return "\n".join(lines)


def _gen_union_clear_body(union_def: UnionDef) -> str:
    lines = ["  %s" % member.clear for member in union_def.members
             if member.clear]
    if not lines:
        lines.append("  // 成员都是可平凡重置的值类型: 无需清理。")
    return "\n".join(lines)


def generate_union_header(union_def: UnionDef, namespace: str) -> str:
    """v8_union_{members}.h -- 联合类型类(json 侧无 typedef 别名)。"""
    deps_headers = set()
    forward_decls = set()
    for member in union_def.members:
        deps_headers |= member.header_includes
        forward_decls |= member.forward_decls
    aliases = "\n".join("using %s = %s;" % (alias, union_def.class_name)
                        for alias in union_def.aliases)
    return cleanup_spacing(UNION_HEADER.format(
        namespace=namespace,
        deps_headers="\n".join(sorted(deps_headers)),
        declaration_class="\n".join(sorted(forward_decls)),
        class_name=union_def.class_name,
        content_types=", ".join(member.content_type
                                for member in union_def.members),
        idl_name=union_def.idl_name,
        constructors=_gen_union_constructor_decls(union_def),
        accessors=_gen_union_accessor_decls(union_def),
        member_vars=_gen_union_member_vars(union_def),
        typedef_aliases=aliases))


def generate_union_source(union_def: UnionDef, namespace: str) -> str:
    """v8_union_{members}.cpp -- Create/Check/ToV8/Trace/Clear 实现。"""
    deps_headers = set()
    for member in union_def.members:
        deps_headers |= member.source_includes
    return cleanup_spacing(UNION_CPP.format(
        namespace=namespace,
        file_base=union_def.file_base,
        class_name=union_def.class_name,
        deps_headers="\n".join(sorted(deps_headers)),
        create_body=_gen_union_create_body(union_def),
        check_def=_gen_union_check_def(union_def),
        constructor_defs=_gen_union_constructor_defs(union_def),
        accessor_defs=_gen_union_accessor_defs(union_def),
        to_v8_cases=_gen_union_to_v8_cases(union_def),
        trace_body=_gen_union_trace_body(union_def),
        clear_body=_gen_union_clear_body(union_def)))


def _collect_union_types(data: dict) -> list:
    """一个 json 定义(dict)里出现的全部联合类型(IDLType), 按类名去重。

    遍历字典字段、构造函数参数、属性返回值、操作参数/返回值、handlers 的
    参数/返回值, 以及 array/promise/function 的元素与联合成员里的联合类型。
    """
    found = {}

    def visit(type_text) -> None:
        if not type_text or not isinstance(type_text, str):
            return
        type_info = IDLType(type_text)
        if type_info.kind == "union":
            found.setdefault(UnionClassName(type_info), type_info)
            # 成员里的联合类型(如 array<(A or B)> 的元素)同样需要生成。
            for member in type_info.members:
                visit(member.idl)
            return
        if type_info.kind in ("array", "promise", "function"):
            visit(type_info.inner.idl if type_info.inner else None)

    for dictionary in data.get("dictionaries", []) or []:
        for item in dictionary.get("fields", []) or []:
            visit(item.get("type", ""))
    # unions 段声明的联合类型(即使没有被任何成员引用也要生成)
    for declaration in data.get("unions", []) or []:
        union_type = parse_union_declaration(declaration)
        if union_type is None:
            continue
        found.setdefault(UnionClassName(union_type), union_type)
        for member in union_type.members:
            visit(member.idl)
    for arg in data.get("constructor", {}).get("args", []) or []:
        visit(arg)
    for attr in data.get("attributes", []) or []:
        visit(attr.get("return", ""))
    for oper in data.get("operations", []) or []:
        for arg in oper.get("args", []) or []:
            visit(arg)
        visit(oper.get("return", ""))
    for handler in data.get("handlers", []) or []:
        visit(handler.get("arg", ""))
        visit(handler.get("return", ""))
    return list(found.values())


def collect_union_types(defn: InterfaceDef) -> list:
    """接口定义里出现的全部联合类型(IDLType), 按类名去重、保持出现顺序。"""
    return _collect_union_types(getattr(defn, "raw", {}) or {})


def union_declared_aliases(data: dict) -> dict:
    """本文件 unions 段声明的别名: {union 类名: [别名, ...]}。"""
    aliases = {}
    for declaration in data.get("unions", []) or []:
        union_type = parse_union_declaration(declaration)
        name = union_declaration_name(declaration)
        if union_type is None or not name:
            continue
        aliases.setdefault(UnionClassName(union_type), []).append(name)
    return aliases


def register_union_declarations(data: dict) -> None:
    """把 json 定义里 unions 段声明/使用的联合类型登记到 g_name_map(内存)。

    `--gen-info-file`(build_name_map)会把它们写进 interface_name_map.json;
    这里保证"声明就在正在生成的这个文件里"时, 别名与联合类型的依赖头解析
    不依赖缓存是否最新(单文件生成 / 单元测试直接调生成函数都成立)。
    """
    data = data or {}
    declared = union_declared_aliases(data)
    for declaration in data.get("unions", []) or []:
        union_type = parse_union_declaration(declaration)
        name = union_declaration_name(declaration)
        if union_type is None or not name:
            continue
        g_name_map[name] = {
            "type": "v8_union",
            "file_name": UnionFileBase(union_type),
            "class_name": UnionClassName(union_type),
            "iface_name": name,
        }
    for union_type in _collect_union_types(data):
        class_name = UnionClassName(union_type)
        if class_name in declared or class_name in g_name_map:
            continue  # 已有 unions 段别名(或已登记)的联合类型不再建匿名条目
        g_name_map[class_name] = {
            "type": "v8_union",
            "file_name": UnionFileBase(union_type),
            "class_name": class_name,
            "iface_name": class_name,
            "anonymous": True,
        }


def generate_union_files(defn: InterfaceDef, union_type, out_dir, dry_run: bool,
                         aliases=None):
    """写出一个联合类型的 v8_union_{members}.h/.cpp(与 idl 工具链同布局)。

    aliases: unions 段声明的别名(生成 `using {别名} = V8Union...;`)。
    """
    union_def = UnionDef(union_type, aliases)
    files = [
        (f"{union_def.file_base}.h",
         generate_union_header(union_def, defn.namespace)),
        (f"{union_def.file_base}.cpp",
         generate_union_source(union_def, defn.namespace)),
    ]
    written = []
    for name, code in files:
        written.append(name)
        if dry_run:
            print(f"=== Would write: {name} ===")
            print(code)
            continue
        out_dir.mkdir(parents=True, exist_ok=True)
        (out_dir / name).write_text(code, encoding="utf-8")
    return written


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

        # unions 段声明的联合类型先登记(别名/依赖头解析不依赖缓存是否最新)。
        register_union_declarations(raw)

        name_lower = get_name_lowercase(defn.name, defn.class_name)
        h_path = out_dir / f"v8_{name_lower}.h"
        cpp_path = out_dir / f"v8_{name_lower}.cpp"

        # 生成 V8 桥接代码
        header_code = generate_v8_bindings_header(defn)
        source_code = generate_v8_bindings_source(defn)
        for dictionary in defn.dictionaries:
            dictionary_name = dictionary.get("name", "")
            lowercase_name = _dictionary_file_base(dictionary_name)
            dictionary_header_code = generate_dictionary_header(defn, dictionary)
            (out_dir / f"{lowercase_name}.h").write_text(dictionary_header_code, encoding="utf-8")
            dictionary_cpp_code = generate_dictionary_source(defn, dictionary)
            (out_dir / f"{lowercase_name}.cpp").write_text(dictionary_cpp_code, encoding="utf-8")

        # 联合类型(json 的 "(A or B)" 与 unions 段声明的别名): 与 idl 工具链的
        # 同一条 union 生成完全相同的类名/文件名与代码; unions 段声明的名字写成
        # `using {name} = V8Union...;`, 其它位置可直接用该别名当类型名。
        declared_aliases = union_declared_aliases(defn.raw)
        for union_type in collect_union_types(defn):
            class_name = UnionClassName(union_type)
            aliases = union_alias_names(class_name,
                                        declared_aliases.get(class_name, []))
            generate_union_files(defn, union_type, out_dir, args.dry_run,
                                 aliases)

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
