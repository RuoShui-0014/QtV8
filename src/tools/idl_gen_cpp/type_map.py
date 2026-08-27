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

# Web IDL base type -> C++ type.  Shared entries match json_gen_cpp's
# IdlCppMap exactly.
IDL_CPP_MAP = {
    # Booleans / integers / floats.
    'boolean': 'bool',
    'byte': 'int8_t',
    'octet': 'uint8_t',
    'short': 'int16_t',
    'unsigned short': 'uint16_t',
    'long': 'int32_t',
    'unsigned long': 'uint32_t',
    'long long': 'int64_t',
    'unsigned long long': 'uint64_t',
    'float': 'float',
    'double': 'double',
    # Strings.
    'DOMString': 'embd::String',
    'ByteString': 'embd::String',
    'USVString': 'embd::String',
    # Special values.
    'any': 'embd::ScriptValue',
    'object': 'embd::ScriptObject',
    'undefined': 'embd::JSUndefined',
    'void': 'void',
}


def _BaseCppType(name):
  """C++ type for a primitive/string type name (Web IDL)."""
  return IDL_CPP_MAP.get(name)


def IsBaseType(type_node):
  """True for primitive / string / any / undefined / object types."""
  if type_node is None:
    return False
  return (type_node.is_primitive or type_node.is_string_type
          or type_node.is_any or type_node.is_undefined)


def IsVoidType(type_node):
  """True for the 'void' return type."""
  return bool(type_node) and type_node.is_primitive \
      and type_node.name == 'void'


def IsObjectType(type_node):
  """True for typerefs (which map to pointers)."""
  return bool(type_node) and type_node.is_typeref


def _TyperefName(type_node):
  """Name of the referenced interface/typedef for a typeref TypeNode."""
  return type_node.inner.name if IsObjectType(type_node) else None


def GetInnerTypeCpp(node, is_arg=True):
  """C++ type for an inner type node (PrimitiveType/StringType/Typeref/...).

  Used for const declarations, whose type is a bare inner node instead of a
  Type wrapper.
  """
  if node is None:
    return 'void'
  if node.cls == 'PrimitiveType':
    return _BaseCppType(node.name) or 'void'
  if node.cls == 'StringType':
    return 'embd::String'
  if node.cls == 'Typeref':
    return node.name + '*'
  if node.cls == 'Any':
    return 'embd::ScriptValue'
  if node.cls == 'Undefined':
    return 'embd::JSUndefined'
  return 'embd::ScriptValue'


def GetTypeCpp(type_node, is_arg=True):
  """Resolve a TypeNode to its C++ type.

  is_arg selects the by-value / by-reference form used in function
  signatures ('const embd::String&', 'const std::vector<T>&').
  """
  if type_node is None:
    return 'void'

  if type_node.is_primitive:
    return _BaseCppType(type_node.name) or 'void'
  if type_node.is_string_type:
    cpp = 'embd::String'
    return 'const %s&' % cpp if is_arg else cpp
  if type_node.is_any:
    return 'embd::ScriptValue'
  if type_node.is_undefined:
    return 'embd::JSUndefined'
  if type_node.is_typeref:
    return _TyperefName(type_node) + '*'

  inner = type_node.inner
  if type_node.is_sequence or type_node.is_frozen_array:
    elem = GetTypeCpp(inner.type, is_arg=False)
    # Object element types (typerefs already end in '*') map to pointers.
    if not IsBaseType(inner.type) and not elem.endswith('*'):
      elem += '*'
    cpp = 'std::vector<%s>' % elem
    return 'const %s&' % cpp if is_arg else cpp
  if type_node.is_promise:
    return 'embd::ScriptPromise<%s>' % GetTypeCpp(inner.type, is_arg=False)
  if type_node.is_record:
    value = GetTypeCpp(inner.value_type, is_arg=False)
    if not IsBaseType(inner.value_type) and not value.endswith('*'):
      value += '*'
    cpp = 'std::vector<std::pair<embd::String, %s>>' % value
    return 'const %s&' % cpp if is_arg else cpp
  if type_node.is_union:
    return 'embd::ScriptValue'
  return 'embd::ScriptValue'


def CollectDependencies(type_node, deps):
  """Collect typeref names referenced by a type (recursively) into deps."""
  if type_node is None:
    return
  if type_node.is_typeref:
    deps.add(_TyperefName(type_node))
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
def _SplitArguments(arguments):
  """Split IDL arguments into (required, optional+variadic)."""
  require_args = []
  option_args = []
  for arg in arguments:
    if arg.optional or arg.ellipsis:
      option_args.append(arg)
    else:
      require_args.append(arg)
  return require_args, option_args


def _ArgCppType(arg, is_arg=True):
  """C++ type of an IDL argument (variadic args become ScriptValue list)."""
  if arg.ellipsis:
    cpp = 'std::vector<embd::ScriptValue>'
    return 'const %s&' % cpp if is_arg else cpp
  return GetTypeCpp(arg.type, is_arg=is_arg)


def _SignatureArgs(arguments, with_defaults=False):
  """'cpp arg_0, cpp arg_1' list for declarations/definitions."""
  out = []
  for i, arg in enumerate(arguments):
    cpp = _ArgCppType(arg, is_arg=True)
    text = '%s arg_%d' % (cpp, i)
    if with_defaults and (arg.optional or arg.ellipsis):
      text += ' = {}'
    out.append(text)
  return out
