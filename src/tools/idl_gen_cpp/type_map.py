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

def get_cpp_type_by_idl(idl_type: str="") -> str:
    idl_type = "null" if idl_type == None else idl_type
    if is_base_idl_type(idl_type):
        return IDL_CPP_MAP[idl_type]
    else:
        return idl_type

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
    return idl_type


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
    return node.name + '*'
  if node.cls == 'Any':
    return 'embd::ScriptValue'
  if node.cls == 'Undefined':
    return 'embd::JSUndefined'
  return 'embd::ScriptValue'


def GetTypeCpp(type_node: Optional[TypeNode]) -> str:
  """C++ type for a TypeNode (compound types resolved structurally).

  TypeNode.name only carries the kind name for compound types ('sequence',
  'Promise', 'record', 'union'), so those are converted to the json-style
  type string first ('array<T>' / 'promise<T>' / 'record<K, V>' / 'any')
  and resolved through the shared string-driven map.
  """
  return get_type_cpp(TypeNodeToIdlString(type_node))


def TypeNodeToIdlString(type_node: Optional[TypeNode]) -> str:
  """TypeNode -> json-style type string ('long', 'Foo', 'array<Foo>', ...)."""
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
    return 'any'
  return type_node.name  # primitives / string types / typerefs / any / ...


def CollectDependencies(type_node: Optional[TypeNode], deps: Set[str]) -> None:
  """Collect typeref names referenced by a type (recursively) into deps."""
  if type_node is None:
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
  elif type_node.is_union:
    for member in inner.members:
      CollectDependencies(member, deps)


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
