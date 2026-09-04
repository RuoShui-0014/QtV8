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
    "..."                   : "std::vector<embd::ScriptValue>",
}

# 类型表达式中的保留记号(与 README「参数类型规则」一致):
#   "optional " 前缀 —— 可选参数; "?" 后缀 —— 可能为 null(同 idl 的 nullable);
#   "..." 变参; array<T>/promise<T>/function<T> —— 复合类型。
_VARIADIC = "..."
_COMPOUND_KINDS = ("array", "promise", "function")


class IDLType:
    """Json 接口定义中一个类型表达式的解析结果对象(与 idl 工具链的 TypeNode 对齐)。

    类型表达式语法(「?」与 webidl/idl 一致, 表示可能为 null):

        [optional ]<类型>[?]

    其中 <类型> 为: 基类型名 / 接口·结构体·回调类型名 / 复合类型
    (array<T> / promise<T> / function<T>, 可嵌套、元素也可为可空类型) / 变参 "..."。

    例:
        "string"               -> 基类型 string
        "string?"              -> 基类型 string, 且可能为 null(nullable)
        "Foo?"                 -> 自定义类型 Foo(接口/结构体), 可能为 null
        "array<int32>"         -> 复合类型 array, 元素为基类型 int32
        "promise<Event>?"      -> 复合类型 promise, 可能为 null
        "optional string"      -> 可选参数(基类型 string)
        "optional Foo?"        -> 可选参数且可能为 null
        "..."                  -> 变参(按可选参数处理, 同旧 is_optional_type)

    解析出的信息:
        idl         原始类型表达式文本
        kind        类型种类: base / typeref / array / promise / function / variadic
        name        基类型名或接口/结构体名; 复合类型为关键字(array/promise/function);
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
        self.kind = "typeref"   # base / typeref / array / promise / function / variadic
        self.name = text        # 见 docstring
        self.inner = None       # 复合类型的元素类型对象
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

        # 4) 基类型名 / 接口·结构体·回调等自定义类型名
        self.name = text
        self.kind = "base" if text in IdlCppMap else "typeref"

    # ── 对象上直接可用的查询(与模块级兼容函数同义) ──────────────────
    def absolute_name(self) -> str:
        """最内层(绝对)类型名: 剥去复合包装后的基类型名/接口名; "..." 保持 "..."。

        等价于 get_absolute_idl_type(self.idl), 例如:
            "optional array<Foo>?" -> "Foo"    "promise<any>" -> "any"
        """
        t = self
        while t.inner is not None and t.kind in _COMPOUND_KINDS:
            t = t.inner
        return t.name

    def cpp_type(self) -> str:
        """C++ 值类型(同 get_type_cpp(self.idl))。"""
        return get_type_cpp(self.idl)

    def define_cpp_type(self, is_arg: bool = True) -> str:
        """接口类骨架声明/定义中的 C++ 类型(同 get_define_cpp_type)。"""
        return get_define_cpp_type(self.idl, is_arg)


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


def is_base_cpp_type(cpp_type: str = "") -> bool:
    if cpp_type:
        return any(cpp_type in str(value) for value in IdlCppMap.values())
    return False


def get_cpp_type_by_idl(idl_type: str = "") -> str:
    """基础类型的 C++ 类型; 非基础类型名原样返回。"""
    idl_type = "null" if idl_type is None else idl_type
    if is_base_idl_type(idl_type):
        return IdlCppMap[idl_type]
    return idl_type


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

    用于依赖收集(判断是否基础类型/哪一接口结构体), 例如:
        "optional array<Foo>?" -> "Foo";  "promise<any>" -> "any";  "..." -> "..."
    """
    idl_type = "undefined" if not idl_type else idl_type
    return IDLType(idl_type).absolute_name()


def get_type_cpp(idl_type):
    """类型表达式对应的 C++ 值类型(binding 生成用), 如:
        string? -> embd::String    Foo? -> Foo    array<Foo> -> std::vector<Foo*>
        promise<Event> -> embd::ScriptPromise<Event>
    (基类型与"可空"同 idl 工具链: '?' 不改变 C++ 类型; 对象类型为指针本身可为 null。)
    """
    idl_type = "undefined" if not idl_type else idl_type
    t = IDLType(idl_type)
    if t.kind == "variadic":
        return IdlCppMap[_VARIADIC]
    if t.kind == "base":
        return IdlCppMap[t.name]
    if t.kind == "typeref":
        return t.name
    if t.kind == "function":
        return t.inner.idl  # 回调类型: 返回回调接口/结构体名, 由声明处加 '*'
    if t.kind == "promise":
        # 内层类型按原文本回填(与旧实现一致), 如 promise<any> -> ScriptPromise<any>
        return f"embd::ScriptPromise<{t.inner.idl}>"
    # array<T>: 元素为基础类型时直接映射, 否则(接口/结构体/回调)按指针存放
    elem_text = _strip_nullable(t.inner.idl)
    elem_cpp = IdlCppMap[elem_text] if is_base_idl_type(elem_text) else f"{elem_text}*"
    return f"std::vector<{elem_cpp}>"


def get_define_cpp_type(idl_type: str = "undefined", is_arg: bool = True) -> str:
    """接口类骨架声明/实现中的 C++ 类型(gen_cpp_source 用)。

    参数(is_arg=True)增加引用/const 修饰: embd::String -> const embd::String&,
    std::vector<...> -> const std::vector<...>&; 返回值为裸值类型。
    接口/结构体/回调类型一律为指针(如 Foo? -> Foo*; function<OnCallback> -> OnCallback*)。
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
        return f"{t.name}*"
    if t.kind == "function":
        return f"{get_cpp_type_by_idl(_strip_nullable(t.inner.idl))}*"
    if t.kind == "promise":
        return f"embd::ScriptPromise<{get_cpp_type_by_idl(_strip_nullable(t.inner.idl))}>"
    if t.kind == "array":
        elem_text = _strip_nullable(t.inner.idl)
        elem_cpp = (IdlCppMap[elem_text] if is_base_idl_type(elem_text)
                    else f"{elem_text}*")
        cpp_type = f"std::vector<{elem_cpp}>"
        return f"const {cpp_type}&" if is_arg else cpp_type
    return f"{t.name}*"  # 不可达: 其余种类均已在上方返回


def is_nullable_string_type(idl_type: str = "") -> bool:
    """是否可空字符串类型("string?").

    返回值/属性值可为 null 的字符串: C++ 值处于 embd::String 的 Null 态时,
    生成代码需以 embd::V8ReturnValue::kNullable 设置返回, 才会转成 JS null
    (见 embedder/v8_get_set_value.h 的 embd::String 重载)。
    """
    if not idl_type:
        return False
    t = IDLType(idl_type)
    return t.nullable and t.kind == "base" and t.name == "string"


def is_nullable_arg_type(idl_type: str = "") -> bool:
    """是否"在 C++ 边界可表达 null"的可空参数类型("string?" 或 "Foo?").

    这类参数在参数检查时放行 JS null/undefined(生成 embd::NullableArgItem,
    见 embedder/check_argument.h), 转换由 V8GetArgValue 完成:
      string? -> embd::String 的 Null 态;  Foo? -> 指针 nullptr(nullptr 转换)。
    数值/复合类型没有 null 表示, '?' 不改变其检查(JS null 仍按类型错误)。
    """
    if not idl_type:
        return False
    t = IDLType(idl_type)
    if not t.nullable:
        return False
    if t.kind == "typeref":
        return True
    return t.kind == "base" and t.name == "string"
