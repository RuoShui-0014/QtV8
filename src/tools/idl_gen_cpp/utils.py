#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Shared helpers for the IDL C++ generators.

Counterpart of json_gen_cpp/utils.py: to_pascal_case / cleanup_spacing are
kept with identical behavior so both tool chains format the same way;
to_lowercase matches json_gen_cpp/gen_json_binding.py's algorithm.  The
remaining helpers are shared by gen_cpp_source.py and gen_cpp_binding.py.
"""

from __future__ import annotations

import glob
import os
import re
import sys
from pathlib import Path
from typing import TYPE_CHECKING, List, Optional, Set, Tuple, Union

if TYPE_CHECKING:
  from idl_ast import AstNode, ConstNode, FileNode, InterfaceNode, KeyNode


def to_pascal_case(s: str) -> str:
  """Uppercase the first character (same as json_gen_cpp/utils.py)."""
  if not s:
    return s
  return s[0].upper() + s[1:]


def cleanup_spacing(text: str) -> str:
  """Collapse runs of 3+ newlines into two (same as json_gen_cpp/utils.py)."""
  return re.sub(r'\n{3,}', '\n\n', text)


def to_lowercase(class_name: str) -> str:
  """PascalCase -> snake_case (same algorithm as json_gen_cpp)."""
  result = []
  for i, ch in enumerate(class_name):
    if ch.isupper():
      if i > 0:
        prev_lower = class_name[i - 1].islower()
        next_lower = i + 1 < len(class_name) and class_name[i + 1].islower()
        if prev_lower or next_lower:
          result.append('_')
      result.append(ch.lower())
    else:
      result.append(ch)
  return ''.join(result)


def Indent(text: str, spaces: int = 2) -> str:
  """Indent every line of a multi-line block."""
  pad = ' ' * spaces
  return '\n'.join(pad + line if line else line for line in text.split('\n'))


def IndentBlock(text: str, spaces: int = 2) -> str:
  """Indent a call block for templates that already indent the first line.

  Those templates place '{call_block}' after two spaces; a blank first line
  absorbs that indent so every generated line carries its own uniform
  two-space indent.
  """
  return '\n' + Indent(text, spaces)


def GetExtAttrValue(node, name, default=None):
    """返回 [name=value] 的值；无该属性返回 default。"""
    for attr in node.ext_attributes:
        if attr.name == name:
            return attr.value if attr.value is not None else default
    return default

def HasExtAttr(node: AstNode, name: str) -> bool:
  """True if the node carries a [Name] extended attribute."""
  return name in {attr.name for attr in node.ext_attributes}

def HasExtAttrToValue(node: AstNode, name: str, value: str|None) -> bool:
  """True if the node carries a [Name] extended attribute."""
  for attr in node.ext_attributes:
    if attr.name == name and attr.value == value:
      return True
  return False


def CallWithArgs(node: AstNode) -> List[str]:
  """'embd::ScriptState* script_state, embd::ExceptionState& exception_state'
  prefix for [ScriptState] / [ExceptionState] members."""
  args = []
  if HasExtAttr(node, 'ScriptState'):
    args.append('embd::ScriptState* script_state')
  if HasExtAttr(node, 'ExceptionState'):
    args.append('embd::ExceptionState& exception_state')
  return args


def FormatConstLiteral(const: ConstNode) -> str:
  """C++ literal for a ConstNode value."""
  value = const.value
  if value is None:
    return '0'
  if isinstance(value, bool):
    return 'true' if value else 'false'
  return str(value)


def EnumItemName(item: str) -> str:
  """'rice' -> 'kRice' (sanitized C++ identifier)."""
  clean = ''.join(ch for ch in item if ch.isalnum() or ch == '_')
  return 'k' + to_pascal_case(clean) if clean else 'kEmpty'


def CollectInterfaceDependencies(iface: InterfaceNode) -> Set[str]:
  """Typeref names referenced by an interface (attrs/ops/ctors/inherit)."""
  from type_map import CollectDependencies
  deps = set()
  if iface.inherit:
    deps.add(iface.inherit.name)
  for attr in iface.attributes:
    CollectDependencies(attr.type, deps)
  for op in iface.operations:
    CollectDependencies(op.return_type, deps)
    for arg in op.arguments:
      CollectDependencies(arg.type, deps)
  for ctor in iface.constructors:
    for arg in ctor.arguments:
      CollectDependencies(arg.type, deps)
  return deps


def DictionaryDefault(key: KeyNode) -> str:
  """C++ default initializer for a dictionary key, or ''."""
  default = key.default
  if default is None or default.value is None:
    return ''
  type_node = key.type
  if type_node is None:
    return ''
  if type_node.is_string_type:
    return '"%s"' % default.value
  if type_node.is_primitive:
    if isinstance(default.value, bool):
      return 'true' if default.value else 'false'
    return str(default.value)
  return ''  # sequence/dictionary/null defaults: leave default-constructed.


def WriteOutput(out_dir: Path, name: str, code: str, dry_run: bool) -> None:
  """Write one generated file (or print it in dry-run mode)."""
  if dry_run:
    print('=== Would write: %s ===' % name)
    print(code)
  else:
    out_dir.mkdir(parents=True, exist_ok=True)
    (out_dir / name).write_text(code, encoding='utf-8')
    # print('Wrote %s' % (out_dir / name))


# Web IDL 源文件后缀：.idl（Chromium/WebKit 惯例）与 .webidl（Gecko 惯例）。
# 注意 .webidl 不会被 xmake 当作 MIDL 源文件，天然避开 MIDL 编译冲突。
IDL_FILE_PATTERNS = ('*.idl', '*.webidl')


def ParseIDLFiles(
    input_path: Union[str, Path]) -> Tuple[List[Path], List[Tuple[Path, FileNode]],
                                           Set[str]]:
  """Parse .idl/.webidl file(s) or a directory.

  Returns (idl_files, parsed, interface_names):
    idl_files       list of Path
    parsed          list of (Path, FileNode AST) -- one per IDL file
    interface_names set of interface names (for v8_ dependency includes)

  Parsing everything up front lets dependency resolution know which names
  are interfaces.
  """
  from idl_ast import idl_node_to_ast
  from idl_parser.idl_lexer import IDLLexer
  from idl_parser.idl_parser import IDLParser, ParseFile

  input_path = Path(input_path).resolve()
  if input_path.is_file():
    idl_files = [input_path]
  else:
    idl_files = sorted(
        Path(p) for pattern in IDL_FILE_PATTERNS
        for p in glob.glob(os.path.join(str(input_path), '**', pattern),
                           recursive=True))

  parser = IDLParser(IDLLexer(), mute_error=True)
  parsed = []
  interface_names = set()
  for idl_file in idl_files:
    filenode = ParseFile(parser, str(idl_file))
    if filenode is None:
      print('Failed to parse %s.' % idl_file, file=sys.stderr)
      continue
    ast = idl_node_to_ast(filenode)
    parsed.append((idl_file, ast))
    for defn in ast.definitions:
      if defn.cls == 'Interface':
        interface_names.add(defn.name)
  return idl_files, parsed, interface_names
