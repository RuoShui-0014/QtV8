#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Web IDL type -> C++ type mapping.

Counterpart of json_gen_cpp/type_map.py, but driven by the typed AST model
(TypeNode from idl_ast.py) instead of type strings.

The base map covers the Web IDL base types (the entries shared with
json_gen_cpp's IdlCppMap -- short/long/double/any/object/... -- are kept
with identical C++ types so both tool chains stay consistent).

Compound types are resolved from the TypeNode structure:
  sequence<T> / FrozenArray<T>  -> std::vector<T>        (T* for object types)
  Promise<T>                    -> embd::ScriptPromise<T>
  record<K, V>                  -> std::vector<std::pair<embd::String, V>>
  union                         -> embd::ScriptValue
  T (typeref)                   -> T*                    (forward declared)
Nullable ('?') keeps the same C++ type; object types are already pointers.

The argument helpers (_SplitArguments / _ArgCppType / _SignatureArgs) are
the counterparts of json_gen_cpp's is_optional_type / get_optional_type /
get_define_cpp_type, shared by the skeleton and V8 bridge generators.
"""

from __future__ import annotations

import re
from typing import TYPE_CHECKING, List, Optional, Set, Tuple

if TYPE_CHECKING:
  from idl_ast import ArgumentNode, AstNode, TypeNode

# Web IDL base type -> C++ type.  Shared entries match json_gen_cpp's
# IdlCppMap exactly.
IDL_CPP_MAP = {
    # idl base type
    'void': 'void',
    'boolean': 'bool',
    "null": "std::nullptr_t",
    'undefined': 'embd::JSUndefined',

    'float': 'float',
    'double': 'double',
    "int16": "int16_t",
    "uint16": "uint16_t",
    "int32": "int32_t",
    "uint32": "uint32_t",
    "int64": "int64_t",
    "uint64": "uint64_t",
    'byte': 'int8_t',
    'octet': 'uint8_t',
    'short': 'int16_t',
    'unsigned short': 'uint16_t',
    'long': 'int32_t',
    'unsigned long': 'uint32_t',
    'long long': 'int64_t',
    'unsigned long long': 'uint64_t',
    'string': 'embd::String',
    'any': 'embd::ScriptValue',
    'object': 'embd::ScriptObject',
    
    # web type
    'DOMString': 'embd::String',
    'ByteString': 'embd::String',
    'USVString': 'embd::String',
}

def is_base_idl_type(idl_type: str="") -> bool:
    if idl_type:
        return idl_type in IDL_CPP_MAP.keys()

def is_base_cpp_type(cpp_type: str="") -> bool:
    if cpp_type:
        return any(cpp_type in str(value) for value in IDL_CPP_MAP.values())

# 生成器注册的 typeref -> C++ 类名解析器。字典(dictionary)生成物的类名带 V8
# 前缀(dictionary ResultOptional -> class V8ResultOptional), 生成代码里的
# typeref 类型因此要解析成生成类名; 未注册时按原类型名处理(类型映射本身与
# 生成器解耦)。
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

def get_cpp_type_by_idl(idl_type: str="") -> str:
    idl_type = "null" if idl_type == None else idl_type
    if is_base_idl_type(idl_type):
        return IDL_CPP_MAP[idl_type]
    return ResolveTyperefClass(idl_type)

def is_optional_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    return "optional " in idl_type or idl_type == "..."
def get_optional_type(idl_type: str) -> str:
    if idl_type == "...":
        return idl_type
    args = idl_type.split(" ")
    args.pop(0)
    arg = " ".join(args)
    return arg

def is_function_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    pattern = r'^function<.*>$'
    return bool(re.match(pattern, idl_type))
def get_function_type(idl_type: str) -> str:
    match = re.search(r'function<(.+?)>', idl_type)
    if match:
        return match.group(1).strip()
    return ""

def is_array_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    pattern = r'^array<.*>$'
    return bool(re.match(pattern, idl_type))
def get_array_type(idl_type: str) -> str:
    match = re.search(r'array<(.+?)>', idl_type)
    if match:
        return match.group(1).strip()
    return ""

def is_promise_type(idl_type: str) -> bool:
    if idl_type == None:
        return False
    pattern = r'^promise<.*>$'
    return bool(re.match(pattern, idl_type))
def get_promise_type(idl_type: str) -> str:
    match = re.search(r'promise<(.+?)>', idl_type)
    if match:
        return match.group(1).strip()
    return ""

def get_absolute_idl_type(idl_type):
    idl_type = "undefined" if not idl_type else idl_type
    if is_optional_type(idl_type):
        if idl_type == "...":
            return idl_type
        idl_type = get_optional_type(idl_type)
        return get_absolute_idl_type(idl_type)
    if is_promise_type(idl_type):
        idl_type = get_promise_type(idl_type)
    elif is_function_type(idl_type):
        idl_type = get_function_type(idl_type)
    elif is_array_type(idl_type):
        idl_type = get_array_type(idl_type)
    return idl_type

def get_type_cpp(idl_type):
    idl_type = "undefined" if not idl_type else idl_type
    if is_optional_type(idl_type):
        idl_type = get_optional_type(idl_type)
    if is_base_idl_type(idl_type):
        return get_cpp_type_by_idl(idl_type)
    
    elif is_promise_type(idl_type):
        return f"embd::ScriptPromise<{get_promise_type(idl_type)}>"
    elif is_function_type(idl_type):
        return get_function_type(idl_type)
    elif is_array_type(idl_type):
        idl_type = get_array_type(idl_type)
        return f"std::vector<{get_cpp_type_by_idl(idl_type)}{"" if is_base_idl_type(idl_type) else "*"}>"
    # typeref: 字典生成物的类名带 V8 前缀, 按生成器注册的解析器取类名。
    return ResolveTyperefClass(idl_type)


def BaseCppType(name: str) -> Optional[str]:
  """C++ type for a primitive/string type name (Web IDL)."""
  return IDL_CPP_MAP.get(name)


def IsBaseType(type_node: Optional[TypeNode]) -> bool:
  """True for primitive / string / any / undefined / object types."""
  if type_node is None:
    return False
  return (type_node.is_primitive or type_node.is_string_type
          or type_node.is_any or type_node.is_undefined)


def IsVoidType(type_node: Optional[TypeNode]) -> bool:
  """True for the 'void' return type."""
  return bool(type_node) and type_node.is_primitive \
      and type_node.name == 'void'


def IsObjectType(type_node: Optional[TypeNode]) -> bool:
  """True for typerefs (which map to pointers)."""
  return bool(type_node) and type_node.is_typeref


def TyperefName(type_node: TypeNode) -> Optional[str]:
  """Name of the referenced interface/typedef for a typeref TypeNode."""
  return type_node.inner.name if IsObjectType(type_node) else None


def GetInnerTypeCpp(node: Optional[AstNode]) -> str:
  """C++ type for an inner type node (PrimitiveType/StringType/Typeref/...).

  Used for const declarations, whose type is a bare inner node instead of a
  Type wrapper.
  """
  if node is None:
    return 'void'
  if node.cls == 'PrimitiveType':
    return BaseCppType(node.name) or 'void'
  if node.cls == 'StringType':
    return 'embd::String'
  if node.cls == 'Typeref':
    return ResolveTyperefClass(node.name) + '*'
  if node.cls == 'Any':
    return 'embd::ScriptValue'
  if node.cls == 'Undefined':
    return 'embd::JSUndefined'
  return 'embd::ScriptValue'


def GetTypeCpp(type_node: Optional[TypeNode]) -> str:
  """C++ type for a TypeNode (compound types resolved structurally).

  TypeNode.name only carries the kind name for compound types ('sequence',
  'Promise', 'record', 'union'), so those are converted to the json-style
  type string first ('array<T>' / 'promise<T>' / 'record<K, V>' / union class
  name) and resolved through the shared string-driven map.
  """
  return get_type_cpp(TypeNodeToIdlString(type_node))


#
# Web IDL union types
#
# 联合类型(union)的命名与成员在两条工具链之间共享: 生成的绑定代码用类名
# (V8Union{A}Or{B}) 作为参数的 C++ 类型(指针), 依赖头与 interface_name_map.json
# 用文件名(v8_union_{a}_{b})。typedef 命名的 union 与直接写在成员上的匿名
# union 只由成员类型决定类名/文件名, 因此同一个 union 类型(不论写在哪里、
# 有几个 typedef 别名)只生成一份类与文件。
_UNION_PRIMITIVE_MEMBER_NAMES = {
    'boolean': 'Boolean',
    'byte': 'Byte',
    'octet': 'Octet',
    'short': 'Short',
    'unsigned short': 'UnsignedShort',
    'long': 'Long',
    'unsigned long': 'UnsignedLong',
    'long long': 'LongLong',
    'unsigned long long': 'UnsignedLongLong',
    'float': 'Float',
    'double': 'Double',
    'object': 'Object',
    'null': 'Null',
}


def UnionMemberName(type_node: Optional[TypeNode]) -> str:
  """成员类型 -> 成员名(V8Union{A}Or{B} 的 A/B, 也是文件名的一节)。

  typeref/字符串类型沿用 IDL 中的写法(Request / USVString), 基础类型转成
  Pascal 形式(unsigned long long -> UnsignedLongLong), 复合类型在元素类型的
  名字后加后缀(sequence<DOMString> -> DOMStringSequence)。
  """
  if type_node is None:
    return 'Undefined'
  if type_node.is_sequence:
    return UnionMemberName(type_node.inner.type) + 'Sequence'
  if type_node.is_frozen_array:
    return UnionMemberName(type_node.inner.type) + 'FrozenArray'
  if type_node.is_observable_array:
    return UnionMemberName(type_node.inner.type) + 'ObservableArray'
  if type_node.is_record:
    return 'Record' + UnionMemberName(type_node.inner.value_type)
  if type_node.is_promise:
    return 'Promise' + UnionMemberName(type_node.inner.type)
  if type_node.is_union:
    return 'Union'
  if type_node.is_any:
    return 'Any'
  if type_node.is_undefined:
    return 'Undefined'
  if type_node.is_primitive:
    return _UNION_PRIMITIVE_MEMBER_NAMES.get(
        type_node.name, _UnionIdentifier(type_node.name or 'Unknown'))
  return _UnionIdentifier(type_node.name or 'Unknown')


def _UnionIdentifier(text: str) -> str:
  """类型文本 -> C++ 标识符片段(去掉 <>, 空格等)。"""
  return ''.join(ch for ch in text if ch.isalnum() or ch == '_')


def UnionMemberIdlText(type_node: Optional[TypeNode]) -> str:
  """成员类型的 IDL 文本(用于 UnionNameInIDL 的 "(A or B)" 名字)。"""
  if type_node is None:
    return 'undefined'
  if type_node.is_sequence:
    return 'sequence<%s>' % UnionMemberIdlText(type_node.inner.type)
  if type_node.is_frozen_array:
    return 'FrozenArray<%s>' % UnionMemberIdlText(type_node.inner.type)
  if type_node.is_observable_array:
    return 'ObservableArray<%s>' % UnionMemberIdlText(type_node.inner.type)
  if type_node.is_record:
    return 'record<%s, %s>' % (
        type_node.inner.key_type.name,
        UnionMemberIdlText(type_node.inner.value_type))
  if type_node.is_promise:
    return 'Promise<%s>' % UnionMemberIdlText(type_node.inner.type)
  return type_node.name or 'union'


def FlattenUnionMembers(type_node: Optional[TypeNode]) -> Tuple[List[TypeNode], bool]:
  """展开嵌套 union -> (成员 TypeNode 列表, 是否包含 null)。

  Web IDL 的联合类型是扁平的: ((A or B) or C) 与 (A or (B or C)) 都是
  (A or B or C)。成员可空(A?)与联合本身可空((A or B)?)都表示该联合包含
  null, 生成一个 kNull 成员; 成员类型 'null' 同样如此。
  """
  members: List[TypeNode] = []
  seen = set()
  includes_null = bool(type_node is not None and type_node.nullable)

  def add(node: Optional[TypeNode]) -> None:
    nonlocal includes_null
    if node is None:
      return
    if node.nullable:
      includes_null = True
    if node.is_union:
      for member in node.inner.members:
        add(member)
      return
    if node.is_primitive and node.name == 'null':
      includes_null = True
      return
    key = TypeNodeToIdlString(node)
    if key in seen:
      return
    seen.add(key)
    members.append(node)

  add(type_node)
  return members, includes_null


def UnionMemberNames(type_node: Optional[TypeNode]) -> List[str]:
  """联合类型的成员名列表(扁平化去重; 包含 null 时末尾追加 'Null')。"""
  members, includes_null = FlattenUnionMembers(type_node)
  names = [UnionMemberName(member) for member in members]
  if includes_null:
    names.append('Null')
  return names


def UnionClassName(type_node: Optional[TypeNode]) -> str:
  """联合类型 -> C++ 类名 'V8Union{A}Or{B}'(可空时 '...OrNull')。"""
  return 'V8Union' + 'Or'.join(UnionMemberNames(type_node))


def UnionFileBase(type_node: Optional[TypeNode]) -> str:
  """联合类型 -> 生成文件 basename 'v8_union_{a}_{b}'(可空时 '..._null')。"""
  return 'v8_union_' + '_'.join(name.lower()
                                for name in UnionMemberNames(type_node))


def UnionIdlName(type_node: Optional[TypeNode]) -> str:
  """联合类型的 IDL 文本 '({A} or {B})'(可空时追加 '?')。"""
  members, includes_null = FlattenUnionMembers(type_node)
  return '(%s)%s' % (' or '.join(UnionMemberIdlText(member)
                                 for member in members),
                     '?' if includes_null else '')


def IsUnionType(node: Optional[AstNode]) -> bool:
  """True for a Web IDL union type node ('(A or B)')."""
  return bool(node) and bool(getattr(node, 'is_union', False))


def TypeNodeToIdlString(type_node: Optional[TypeNode]) -> str:
  """TypeNode -> json-style type string ('long', 'Foo', 'array<Foo>', ...).

  联合类型用生成的联合类型类名(union typedef 与匿名 union 都是它), 与
  GetTypeCpp() 的 C++ 类型一致。
  """
  if type_node is None:
    return 'undefined'
  if type_node.is_sequence or type_node.is_frozen_array:
    return 'array<%s>' % TypeNodeToIdlString(type_node.inner.type)
  if type_node.is_promise:
    return 'promise<%s>' % TypeNodeToIdlString(type_node.inner.type)
  if type_node.is_record:
    return 'record<%s, %s>' % (
        TypeNodeToIdlString(type_node.inner.key_type),
        TypeNodeToIdlString(type_node.inner.value_type))
  if type_node.is_union:
    return UnionClassName(type_node)
  return type_node.name  # primitives / string types / typerefs / any / ...


def CollectDependencies(type_node: Optional[TypeNode], deps: Set[str]) -> None:
  """Collect typeref names referenced by a type (recursively) into deps.

  联合类型收集生成的联合类型类名(依赖方只需包含它的头文件), 不再递归到成员
  类型: 成员类型只出现在生成的 union 类里。
  """
  if type_node is None:
    return
  if type_node.is_union:
    deps.add(UnionClassName(type_node))
    return
  if type_node.is_typeref:
    deps.add(TyperefName(type_node))
  inner = type_node.inner
  if inner is None:
    return
  if type_node.is_sequence or type_node.is_frozen_array:
    CollectDependencies(inner.type, deps)
  elif type_node.is_promise:
    CollectDependencies(inner.type, deps)
  elif type_node.is_record:
    CollectDependencies(inner.value_type, deps)
  elif type_node.is_observable_array:
    CollectDependencies(inner.type, deps)


#
# Argument helpers (counterparts of json_gen_cpp's type-string helpers)
#
def SplitArguments(
    arguments: List[ArgumentNode]) -> Tuple[List[ArgumentNode], List[ArgumentNode]]:
  """Split IDL arguments into (required, optional+variadic)."""
  require_args = []
  option_args = []
  for arg in arguments:
    if arg.optional or arg.ellipsis:
      option_args.append(arg)
    else:
      require_args.append(arg)
  return require_args, option_args


def ArgCppType(arg: ArgumentNode, is_arg: bool = True) -> str:
  """C++ type of an IDL argument (variadic args become ScriptValue list)."""
  if arg.ellipsis:
    cpp = 'std::vector<embd::ScriptValue>'
    return f'const {cpp}&' if is_arg else cpp
  return GetTypeCpp(arg.type)


def SignatureArgs(arguments: List[ArgumentNode],
                   with_defaults: bool = False) -> List[str]:
  """'cpp arg_0, cpp arg_1' list for declarations/definitions."""
  out = []
  for i, arg in enumerate(arguments):
    cpp = ArgCppType(arg, is_arg=True)
    text = f'{cpp} arg_{i}'
    if with_defaults and (arg.optional or arg.ellipsis):
      text += ' = {}'
    out.append(text)
  return out
