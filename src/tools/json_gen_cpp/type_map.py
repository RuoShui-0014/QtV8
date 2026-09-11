import re
from typing import Optional

# JSON/IDL 基础类型 -> C++ 类型映射表
# (与 idl_gen_cpp 工具链共用的条目保持一致, 两条工具链产出相同 C++ 类型)。
IdlCppMap = {
    "any"                   : "embd::ScriptValue",
    "object"                : "embd::ScriptObject",
    "null"                  : "std::nullptr_t",
    "undefined"             : "embd::JSUndefined",
    "string"                : "embd::String",
    "boolean"               : "bool",
    "int16"                 : "int16_t",
    "uint16"                : "uint16_t",
    "int32"                 : "int32_t",
    "uint32"                : "uint32_t",
    "int64"                 : "int64_t",
    "uint64"                : "uint64_t",
    "double"                : "double",
    "short"                 : "int16_t",
    "unsigned short"        : "uint16_t",
    "long"                  : "int32_t",
    "unsigned long"         : "uint32_t",
    "long long"             : "int64_t",
    "unsigned long long"    : "uint64_t",
    # Web 字符串类型(与 idl 工具链的 IdlCppMap 同名条目一致: DOMString 等):
    # 联合类型等场景里两条工具链可以用同一份类型文本。
    "DOMString"             : "embd::String",
    "ByteString"            : "embd::String",
    "USVString"             : "embd::String",
    "..."                   : "std::vector<embd::ScriptValue>",
}

# C++ 映射为 embd::String 的基础类型("string" 与 Web 字符串类型)。
STRING_BASE_TYPES = ("string", "DOMString", "ByteString", "USVString")

# 类型表达式中的保留记号(与 README「参数类型规则」一致):
#   "optional " 前缀 —— 可选参数; "?" 后缀 —— 可能为 null(同 idl 的 nullable);
#   "..." 变参; array<T>/promise<T>/function<T> —— 复合类型;
#   (A or B) —— 联合类型(同 idl/webidl 的 union, 见 type_map 的 union 命名)。
_VARIADIC = "..."
_COMPOUND_KINDS = ("array", "promise", "function")
_UNION_KIND = "union"


class IDLType:
    """Json 接口定义中一个类型表达式的解析结果对象(与 idl 工具链的 TypeNode 对齐)。

    类型表达式语法(「?」与 webidl/idl 一致, 表示可能为 null):

        [optional ]<类型>[?]

    其中 <类型> 为: 基类型名 / 接口·字典·回调类型名 / 复合类型
    (array<T> / promise<T> / function<T>, 可嵌套、元素也可为可空类型) / 变参 "..."。

    例:
        "string"               -> 基类型 string
        "string?"              -> 基类型 string, 且可能为 null(nullable)
        "Foo?"                 -> 自定义类型 Foo(接口/字典), 可能为 null
        "array<int32>"         -> 复合类型 array, 元素为基类型 int32
        "promise<Event>?"      -> 复合类型 promise, 可能为 null
        "optional string"      -> 可选参数(基类型 string)
        "optional Foo?"        -> 可选参数且可能为 null
        "..."                  -> 变参(按可选参数处理, 同旧 is_optional_type)

    解析出的信息:
        idl         原始类型表达式文本
        kind        类型种类: base / typeref / array / promise / function / variadic
        name        基类型名或接口/字典名; 复合类型为关键字(array/promise/function);
                    变参为 "..."
        inner       复合类型的元素类型对象(IDLType), 如 array<int32> 的 int32;
                    非复合类型为 None
        optional    参数是否可选("optional " 前缀; "..." 视为可选)
        nullable    是否可能为 null('?' 后缀)

    说明: 与 idl 工具链一致, 可空('?')只携带"可能为 null"信息, 不改变 C++ 类型
    (对象/接口类型本身是指针, 已可为 null)。
    """

    def __init__(self, idl: Optional[str] = None):
        text = idl.strip() if isinstance(idl, str) else ""
        self.idl = text
        self.optional = False   # "optional " 前缀(可选参数; "..." 也视为可选)
        self.nullable = False   # "?" 后缀(可能为 null, 同 idl 的 nullable)
        self.variadic = False   # "..." 变参
        self.kind = "typeref"   # base / typeref / array / promise / function / union / variadic
        self.name = text        # 见 docstring
        self.inner = None       # 复合类型的元素类型对象
        self.members = []       # 联合类型的成员类型对象列表
        if not text:
            return  # 空类型: 正常调用方会先默认成 "undefined", 这里仅防御。

        # 1) "optional " 前缀
        if text.startswith("optional "):
            self.optional = True
            text = text[len("optional "):].strip()
        if text == _VARIADIC:
            self.variadic = True
            self.optional = True  # 与旧 is_optional_type("...") 的语义一致
            self.kind = "variadic"
            self.name = text
            return

        # 2) "?" 可空后缀(可能为 null)
        while text.endswith("?"):
            self.nullable = True
            text = text[:-1]
        if not text:
            return

        # 3) 复合类型 array<T> / promise<T> / function<T>
        #    用括号配对扫描找内层文本, 支持嵌套(如 array<array<int32>>)。
        m = re.match(r"^(array|promise|function)<", text)
        if m:
            depth = 0
            close = -1
            for i in range(m.end(), len(text)):
                ch = text[i]
                if ch == "<":
                    depth += 1
                elif ch == ">":
                    if depth == 0:
                        close = i
                        break
                    depth -= 1
            if close == len(text) - 1:  # 最后一个字符必须是配对闭合的 '>'
                inner_text = text[m.end():close].strip()
                if inner_text:
                    self.kind = m.group(1)
                    self.name = self.kind
                    self.inner = IDLType(inner_text)
                    return

        # 3.5) 联合类型 (A or B): 最外层括号配对, 成员按顶层 " or " 分隔;
        #      成员本身可以是嵌套联合(生成时展开)或复合类型。
        if text.startswith("("):
            close = _matching_bracket(text, 0, "(", ")")
            if close == len(text) - 1:
                members = [_parse_union_member(part)
                           for part in _split_union_members(text[1:close])]
                members = [member for member in members if member is not None]
                if len(members) >= 2:
                    self.kind = _UNION_KIND
                    self.name = _UNION_KIND
                    self.members = members
                    return

        # 4) 基类型名 / 接口·字典·回调等自定义类型名
        self.name = text
        self.kind = "base" if text in IdlCppMap else "typeref"

    # ── 对象上直接可用的查询(与模块级兼容函数同义) ──────────────────
    def absolute_name(self) -> str:
        """最内层(绝对)类型名: 剥去复合包装后的基类型名/接口名; "..." 保持 "..."。

        等价于 get_absolute_idl_type(self.idl), 例如:
            "optional array<Foo>?" -> "Foo"    "promise<any>" -> "any"
        联合类型返回生成的联合类型类名(见 UnionClassName), 例如:
            "(Request or USVString)" -> "V8UnionRequestOrUSVString"
        """
        t = self
        while t.inner is not None and t.kind in _COMPOUND_KINDS:
            t = t.inner
        if t.kind == _UNION_KIND:
            return UnionClassName(t)
        return t.name

    def cpp_type(self) -> str:
        """C++ 值类型(同 get_type_cpp(self.idl))。"""
        return get_type_cpp(self.idl)

    def define_cpp_type(self, is_arg: bool = True) -> str:
        """接口类骨架声明/定义中的 C++ 类型(同 get_define_cpp_type)。"""
        return get_define_cpp_type(self.idl, is_arg)


# ──────────────────────────────────────────────────────────────────────
# 联合类型 (union): 命名与成员(与 idl_gen_cpp/type_map.py 的规则逐字一致,
# 同一条 union 类型文本在两条工具链里生成相同的类名/文件名/成员名)。
#
#   (Request or USVString) -> V8UnionRequestOrUSVString / v8_union_request_usvstring
#
# json 侧没有 typedef 概念, 联合类型都按"匿名"处理: 类名/文件名只由成员类型
# 决定, 因此同一个 union 写在哪里都只生成一份类与文件。
# ──────────────────────────────────────────────────────────────────────

# 成员类型 -> 成员名(V8Union{A}Or{B} 的 A/B, 也是文件名的一节)。
# 与 idl 相同的条目保持同名(boolean/short/long/double/...); int16 等
# json 专属别名按 Pascal 形式取名; 字符串类型沿用 IDL 中的写法
# (string 是 json 的基础类型, 对应 V8Union...OrString)。
_UNION_MEMBER_NAMES = {
    "boolean": "Boolean",
    "byte": "Byte",
    "octet": "Octet",
    "short": "Short",
    "unsigned short": "UnsignedShort",
    "long": "Long",
    "unsigned long": "UnsignedLong",
    "long long": "LongLong",
    "unsigned long long": "UnsignedLongLong",
    "float": "Float",
    "double": "Double",
    "int16": "Int16",
    "uint16": "Uint16",
    "int32": "Int32",
    "uint32": "Uint32",
    "int64": "Int64",
    "uint64": "Uint64",
    "string": "String",
    "any": "Any",
    "object": "Object",
    "undefined": "Undefined",
    "null": "Null",
    "...": "Variadic",
}

# JS 数值成员(IsNumber 分支)对应的基础类型名。
UNION_NUMERIC_TYPE_NAMES = frozenset((
    "byte", "octet", "short", "unsigned short", "long", "unsigned long",
    "long long", "unsigned long long", "int16", "uint16", "int32", "uint32",
    "int64", "uint64", "float", "double",
))


def _matching_bracket(text: str, start: int, open_ch: str, close_ch: str) -> int:
    """返回 text[start] 处括号的配对位置; 不配对时返回 -1。"""
    if start >= len(text) or text[start] != open_ch:
        return -1
    depth = 0
    for i in range(start, len(text)):
        ch = text[i]
        if ch == open_ch:
            depth += 1
        elif ch == close_ch:
            depth -= 1
            if depth == 0:
                return i
    return -1


def _split_union_members(text: str) -> list:
    """联合类型成员文本按顶层 " or " 分隔(忽略 <> 与 () 内部的 " or ")。"""
    parts = []
    depth = 0
    current = []
    i = 0
    while i < len(text):
        ch = text[i]
        if ch in "<(":
            depth += 1
        elif ch in ">)":
            depth -= 1
        if depth == 0 and text.startswith(" or ", i):
            parts.append("".join(current).strip())
            current = []
            i += len(" or ")
            continue
        current.append(ch)
        i += 1
    parts.append("".join(current).strip())
    return [part for part in parts if part]


def _parse_union_member(text: str) -> Optional["IDLType"]:
    """一个联合成员文本 -> IDLType; 空成员/变参成员返回 None。"""
    member = IDLType(text)
    if not member.idl or member.variadic or member.optional:
        return None
    return member


def _union_identifier(text: str) -> str:
    """类型文本 -> C++ 标识符片段(去掉 <>, 空格等)。"""
    return "".join(ch for ch in text if ch.isalnum() or ch == "_")


def UnionMemberName(type_info) -> str:
    """成员类型 -> 成员名(V8Union{A}Or{B} 的 A/B, 也是文件名的一节)。

    typeref/字符串类型沿用 IDL 中的写法(Request / USVString), 基础类型转成
    Pascal 形式(unsigned long long -> UnsignedLongLong), 复合类型在元素类型的
    名字后加后缀(array<DOMString> -> DOMStringSequence)。
    """
    if type_info is None:
        return "Undefined"
    if type_info.kind == "array":
        return UnionMemberName(type_info.inner) + "Sequence"
    if type_info.kind == "promise":
        return "Promise" + UnionMemberName(type_info.inner)
    if type_info.kind == "function":
        # function<OnCallback> 与 idl 侧的回调接口 typeref 同名(OnCallback)。
        return UnionMemberName(type_info.inner)
    if type_info.kind == _UNION_KIND:
        return "Union"  # 嵌套联合会被展开, 正常不会走到这里
    if type_info.kind == "variadic":
        return "Variadic"
    return _UNION_MEMBER_NAMES.get(type_info.name,
                                   _union_identifier(type_info.name or "Unknown"))


def UnionMemberIdlText(type_info) -> str:
    """成员类型的 IDL 文本(用于 UnionNameInIDL 的 "(A or B)" 名字)。"""
    if type_info is None:
        return "undefined"
    return _strip_nullable(type_info.idl) or "undefined"


def FlattenUnionMembers(type_info):
    """展开嵌套 union -> (成员 IDLType 列表, 是否包含 null)。

    与 idl 一致: ((A or B) or C) 与 (A or (B or C)) 都是 (A or B or C);
    成员可空(A?)与联合本身可空((A or B)?)都表示联合包含 null。
    """
    members = []
    seen = set()
    includes_null = bool(type_info is not None and type_info.nullable)

    def add(node) -> None:
        nonlocal includes_null
        if node is None:
            return
        if node.nullable:
            includes_null = True
        if node.kind == _UNION_KIND:
            for member in node.members:
                add(member)
            return
        if node.kind == "base" and node.name == "null":
            includes_null = True
            return
        key = _strip_nullable(node.idl)
        if key in seen:
            return
        seen.add(key)
        members.append(node)

    add(type_info)
    return members, includes_null


def UnionMemberNames(type_info) -> list:
    """联合类型的成员名列表(扁平化去重; 包含 null 时末尾追加 'Null')。"""
    members, includes_null = FlattenUnionMembers(type_info)
    names = [UnionMemberName(member) for member in members]
    if includes_null:
        names.append("Null")
    return names


def UnionClassName(type_info) -> str:
    """联合类型 -> C++ 类名 'V8Union{A}Or{B}'(可空时 '...OrNull')。"""
    return "V8Union" + "Or".join(UnionMemberNames(type_info))


def UnionFileBase(type_info) -> str:
    """联合类型 -> 生成文件 basename 'v8_union_{a}_{b}'(可空时 '..._null')。"""
    return "v8_union_" + "_".join(name.lower()
                                  for name in UnionMemberNames(type_info))


def UnionIdlName(type_info) -> str:
    """联合类型的 IDL 文本 '({A} or {B})'(可空时追加 '?')。"""
    members, includes_null = FlattenUnionMembers(type_info)
    return "(%s)%s" % (" or ".join(UnionMemberIdlText(member)
                                   for member in members),
                       "?" if includes_null else "")


def is_union_type(idl_type="") -> bool:
    """类型表达式是否是联合类型( '(A or B)' )。"""
    if isinstance(idl_type, IDLType):
        return idl_type.kind == _UNION_KIND
    if not idl_type:
        return False
    return IDLType(idl_type).kind == _UNION_KIND


def get_union_type(idl_type="") -> Optional[IDLType]:
    """联合类型的 IDLType 对象; 非联合类型返回 None。"""
    type_info = idl_type if isinstance(idl_type, IDLType) else IDLType(idl_type)
    return type_info if type_info.kind == _UNION_KIND else None


def is_string_base_type(name: str) -> bool:
    """是否为映射到 embd::String 的字符串类型(string / DOMString / ...)。"""
    return name in STRING_BASE_TYPES


def parse_union_declaration(declaration) -> Optional[IDLType]:
    """json 定义的 `unions` 条目 -> 联合类型 IDLType(非联合声明返回 None)。

    与 idl 的 `typedef (A or B) Name;` 对应, 支持两种写法:

        { "name": "HeadersInit", "members": [ "Request", "USVString" ] }
        { "name": "HeadersInit", "type": "(Request or USVString)" }

    可空联合用 `"nullable": true`(等价于在类型文本后加 "?"), 例如:

        { "name": "MaybeHeaders", "members": [ "Request", "USVString" ],
          "nullable": true }

    返回的 IDLType 只描述 union 类型本身(成员/是否可空); 别名(条目的 "name")
    由生成器写成 `using {name} = V8Union...;` 并登记到 interface_name_map.json,
    因此其它位置可以直接用这个别名当类型名。
    """
    if not isinstance(declaration, dict):
        return None
    text = declaration.get("type")
    union_type = None
    if isinstance(text, str) and text.strip():
        candidate = IDLType(text)
        if candidate.kind == _UNION_KIND:
            union_type = candidate
    if union_type is None:
        members = declaration.get("members")
        if not isinstance(members, (list, tuple)) or len(members) < 2:
            return None
        member_texts = [str(member).strip() for member in members
                        if str(member).strip()]
        if len(member_texts) < 2:
            return None
        candidate = IDLType("(%s)" % " or ".join(member_texts))
        if candidate.kind != _UNION_KIND:
            return None
        union_type = candidate
    if declaration.get("nullable") and not union_type.nullable:
        candidate = IDLType(union_type.idl + "?")
        if candidate.kind != _UNION_KIND:
            return None
        union_type = candidate
    return union_type


def union_declaration_name(declaration) -> str:
    """`unions` 条目声明的别名(即 `using {name} = V8Union...;` 的名字)。"""
    if not isinstance(declaration, dict):
        return ""
    name = declaration.get("name")
    return name.strip() if isinstance(name, str) else ""


# ──────────────────────────────────────────────────────────────────────
# 兼容的字符串辅助函数(json_gen_cpp 旧 API, 现内部均走 IDLType 解析;
# 在已支持的输入上的行为与旧实现完全一致, 并新增对 "?" 可空类型的支持)。
# ──────────────────────────────────────────────────────────────────────

def is_base_idl_type(idl_type: str = "") -> bool:
    """类型字符串本身是否是基础类型(映射表成员, 含变参 "...").

    与旧实现一致按原字符串判断: 复合类型("array<Foo>")与可空类型("string?")
    返回 False —— 需要先经 get_absolute_idl_type() 取绝对类型名。
    """
    if idl_type:
        return idl_type in IdlCppMap.keys()
    return False


# 生成器注册的 typeref -> C++ 类名解析器。字典(dictionary)生成物的类名带 V8
# 前缀(dictionary ResultOptional -> class V8ResultOptional), 生成代码里的 typeref
# 类型因此要解析成生成类名; 未注册时按原类型名处理。
_g_typeref_class_resolver = None


def SetTyperefClassResolver(resolver) -> None:
    """注册 typeref 类型名 -> C++ 类名 的解析器(见 gen_cpp_binding)。"""
    global _g_typeref_class_resolver
    _g_typeref_class_resolver = resolver


def ResolveTyperefClass(name: str) -> str:
    """typeref 的 C++ 类名(默认原类型名)。"""
    if not name or _g_typeref_class_resolver is None:
        return name
    return _g_typeref_class_resolver(name)


def is_base_cpp_type(cpp_type: str = "") -> bool:
    if cpp_type:
        return any(cpp_type in str(value) for value in IdlCppMap.values())
    return False


def get_cpp_type_by_idl(idl_type: str = "") -> str:
    """基础类型的 C++ 类型; 非基础类型名按生成类名解析。"""
    idl_type = "null" if idl_type is None else idl_type
    if is_base_idl_type(idl_type):
        return IdlCppMap[idl_type]
    return ResolveTyperefClass(idl_type)


# "optional " 前缀只出现在参数类型串的最前面(见 README), 这两个函数保持旧实现。
def is_optional_type(idl_type: str) -> bool:
    if idl_type is None:
        return False
    return "optional " in idl_type or idl_type == "..."


def get_optional_type(idl_type: str) -> str:
    """剥去 "optional " 前缀; "..." 原样返回(须先经 is_optional_type 判断)。"""
    if idl_type == "...":
        return idl_type
    args = idl_type.split(" ")
    args.pop(0)
    arg = " ".join(args)
    return arg


def is_function_type(idl_type: str) -> bool:
    if not idl_type:
        return False
    return IDLType(idl_type).kind == "function"


def get_function_type(idl_type: str) -> str:
    """function<T> 的内层类型文本 T(如 function<OnCallback> -> "OnCallback")。"""
    if not idl_type:
        return ""
    t = IDLType(idl_type)
    if t.kind == "function" and t.inner is not None:
        return t.inner.idl
    return ""


def is_array_type(idl_type: str) -> bool:
    if not idl_type:
        return False
    return IDLType(idl_type).kind == "array"


def get_array_type(idl_type: str) -> str:
    """array<T> 的内层类型文本 T(如 array<Foo>? -> "Foo")。"""
    if not idl_type:
        return ""
    t = IDLType(idl_type)
    if t.kind == "array" and t.inner is not None:
        return t.inner.idl
    return ""


def is_promise_type(idl_type: str) -> bool:
    if not idl_type:
        return False
    return IDLType(idl_type).kind == "promise"


def get_promise_type(idl_type: str) -> str:
    """promise<T> 的内层类型文本 T(如 promise<Event> -> "Event")。"""
    if not idl_type:
        return ""
    t = IDLType(idl_type)
    if t.kind == "promise" and t.inner is not None:
        return t.inner.idl
    return ""


def _strip_nullable(text: str) -> str:
    """剥去类型文本尾部的 "?"(可空不改变 C++ 类型, 与 idl 工具链一致)。"""
    while text.endswith("?"):
        text = text[:-1]
    return text


def get_absolute_idl_type(idl_type):
    """绝对(最内层)类型名: 剥去 optional 前缀/复合包装/可空后缀后的类型名。

    用于依赖收集(判断是否基础类型/哪一接口字典), 例如:
        "optional array<Foo>?" -> "Foo";  "promise<any>" -> "any";  "..." -> "..."
    """
    idl_type = "undefined" if not idl_type else idl_type
    return IDLType(idl_type).absolute_name()


def get_type_cpp(idl_type):
    """类型表达式对应的 C++ 值类型(binding 生成用), 如:
        string? -> embd::String    Foo? -> Foo    array<Foo> -> std::vector<Foo*>
        promise<Event> -> embd::ScriptPromise<Event>
        (Request or USVString) -> V8UnionRequestOrUSVString(生成的联合类型类)
    (基类型与"可空"同 idl 工具链: '?' 不改变 C++ 类型; 对象/联合类型为指针本身可为 null。)
    """
    idl_type = "undefined" if not idl_type else idl_type
    t = IDLType(idl_type)
    if t.kind == "variadic":
        return IdlCppMap[_VARIADIC]
    if t.kind == "base":
        return IdlCppMap[t.name]
    if t.kind == "typeref":
        return ResolveTyperefClass(t.name)
    if t.kind == _UNION_KIND:
        return UnionClassName(t)
    if t.kind == "function":
        return t.inner.idl  # 回调类型: 返回回调接口/字典名, 由声明处加 '*'
    if t.kind == "promise":
        # 内层类型按原文本回填(与旧实现一致), 如 promise<any> -> ScriptPromise<any>
        return f"embd::ScriptPromise<{t.inner.idl}>"
    # array<T>: 元素为基础类型时直接映射, 否则(接口/字典/回调/联合类型)按指针存放
    elem_text = _strip_nullable(t.inner.idl)
    elem_cpp = (IdlCppMap[elem_text] if is_base_idl_type(elem_text)
                else f"{get_type_cpp(elem_text)}*")
    return f"std::vector<{elem_cpp}>"


def get_define_cpp_type(idl_type: str = "undefined", is_arg: bool = True) -> str:
    """接口类骨架声明/实现中的 C++ 类型(gen_cpp_source 用)。

    参数(is_arg=True)增加引用/const 修饰: embd::String -> const embd::String&,
    std::vector<...> -> const std::vector<...>&; 返回值为裸值类型。
    接口/字典/回调/联合类型一律为指针(如 Foo? -> Foo*; (A or B) -> V8UnionAOrB*)。
    """
    idl_type = "undefined" if not idl_type else idl_type
    t = IDLType(idl_type)
    if t.kind in ("base", "variadic"):
        cpp_type = IdlCppMap[t.name]
        if is_arg and cpp_type == "embd::String":
            cpp_type = "const embd::String&"
        elif is_arg and cpp_type == "std::vector<embd::ScriptValue>":
            cpp_type = "const std::vector<embd::ScriptValue>&"
        return cpp_type
    if t.kind == "typeref":
        return f"{ResolveTyperefClass(t.name)}*"
    if t.kind == _UNION_KIND:
        return f"{UnionClassName(t)}*"
    if t.kind == "function":
        return f"{get_cpp_type_by_idl(_strip_nullable(t.inner.idl))}*"
    if t.kind == "promise":
        return f"embd::ScriptPromise<{get_cpp_type_by_idl(_strip_nullable(t.inner.idl))}>"
    if t.kind == "array":
        elem_text = _strip_nullable(t.inner.idl)
        elem_cpp = (IdlCppMap[elem_text] if is_base_idl_type(elem_text)
                    else f"{get_type_cpp(elem_text)}*")
        cpp_type = f"std::vector<{elem_cpp}>"
        return f"const {cpp_type}&" if is_arg else cpp_type
    return f"{t.name}*"  # 不可达: 其余种类均已在上方返回


def is_nullable_string_type(idl_type: str = "") -> bool:
    """是否可空字符串类型("string?" / "DOMString?").

    返回值/属性值可为 null 的字符串: C++ 值处于 embd::String 的 Null 态时,
    生成代码需以 embd::V8ReturnValue::kNullable 设置返回, 才会转成 JS null
    (见 embedder/v8_get_set_value.h 的 embd::String 重载)。
    """
    if not idl_type:
        return False
    t = IDLType(idl_type)
    return t.nullable and t.kind == "base" and is_string_base_type(t.name)


def is_nullable_arg_type(idl_type: str = "") -> bool:
    """是否"在 C++ 边界可表达 null"的可空参数类型("string?"/"Foo?"/"(A or B)?").

    这类参数在参数检查时放行 JS null/undefined(生成 embd::NullableArgItem,
    见 embedder/check_argument.h), 转换由 V8GetArgValue 完成:
      string? -> embd::String 的 Null 态;  Foo? / (A or B)? -> 指针 nullptr。
    数值/复合类型没有 null 表示, '?' 不改变其检查(JS null 仍按类型错误)。
    """
    if not idl_type:
        return False
    t = IDLType(idl_type)
    if not t.nullable:
        return False
    if t.kind in ("typeref", _UNION_KIND):
        return True
    return t.kind == "base" and is_string_base_type(t.name)
