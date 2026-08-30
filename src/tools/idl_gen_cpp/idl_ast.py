#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""IDL AST -> JSON / typed Python class conversion.

The idl_parser module produces a generic AST of IDLNode objects whose node
kind is a plain string (e.g. 'Interface', 'Type').  This module turns that
generic tree into two complete, lossless representations:

1. JSON format
   A plain dict tree (class/name/value/value_type/props/children) which is
   trivially serializable with json.dumps() and reconstructible with
   json_to_ast().  Nothing is dropped: every property (FILENAME, LINENO,
   POSITION, ERRORS, WARNINGS and every extended-attribute flag such as
   READONLY / STATIC / NULLABLE / PARTIAL / ...) and every child node is
   preserved.

2. Python class format
   A hierarchy of plain classes in the style of InterfaceDef in
   json_gen_cpp/gen_json_binding.py: one class per AST node kind produced
   by the parser (FileNode, InterfaceNode, AttributeNode, TypeNode, ...),
   each parsing its raw data in __init__ into concrete, directly usable
   member attributes.  Code generators can therefore write e.g.::

       iface = ast.definitions[0]          # InterfaceNode
       iface.name / iface.partial / iface.mixin / iface.inherit
       attr = iface.attributes[0]
       attr.name / attr.readonly / attr.type.name / attr.type.nullable
       op = iface.operations[0]
       op.return_type.name / op.arguments[0].name / op.arguments[0].optional

   No data is lost in this conversion either: every node keeps its full raw
   properties (props) and ordered children, so the tree can be regenerated
   (or JSON-serialized) at any time.  idl_node_to_ast() converts a parsed
   IDLNode tree into these classes and ast_to_py_source() renders the tree
   back as executable Python source (a module-level AST variable built from
   class constructor calls).

All 40+ node kinds emitted by the parser grammar are registered in
NODE_CLASSES; check_parser_completeness() verifies the registry against the
parser source so that no production is ever missed.
"""

from __future__ import annotations

import argparse
import glob
import json
import os
import re
import sys
from typing import TYPE_CHECKING, Any, Dict, List, Optional, Set, Tuple

if TYPE_CHECKING:
    from idl_parser.idl_node import IDLNode


def _ExtAttributeList(node: AstNode) -> List[ExtAttributeNode]:
    """Flatten the single ExtAttributes child into a list of ExtAttributeNode.

    The parser wraps a member's extended attributes in one ExtAttributes node;
    code generators are better served by a plain list, so every node class
    exposes ``ext_attributes`` as a flat list (the wrapper itself remains in
    children, so nothing is lost).
    """
    wrapper = node.GetOne('ExtAttributes')
    return list(wrapper.children) if wrapper else []


def _ArgumentList(node: AstNode) -> List[ArgumentNode]:
    """Flatten an Arguments child into a list of ArgumentNode.

    Only real Argument children are included; parse error recovery nodes
    (Error) stay in the Arguments wrapper's children / error_nodes, so
    generators can iterate arguments without special-casing errors.
    """
    wrapper = node.GetOne('Arguments')
    if not wrapper:
        return []
    return [child for child in wrapper.children if child.cls == 'Argument']

def GetExtAttrValue(node: AstNode, name: str, default=None):
    """返回 [name=value] 的值；无该属性返回 default。"""
    for attr in node.ext_attributes:
        if attr.name == name:
            return attr.value if attr.value is not None else default
    return default

#
# Base AST node
#
class AstNode(object):
    """Base class of the typed AST model.

    Keeps the full raw data of the parser node -- kind (cls), NAME/VALUE/TYPE
    properties (name/value/value_type), all remaining properties (props) and
    all children in order -- so no information is ever lost.  Subclasses parse
    this raw data into concrete member attributes in __init__ (InterfaceDef
    style), which code generators can use directly.
    """

    def __init__(self, cls: str, name: Optional[str] = None, value: Any = None,
                 value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        self.cls: str = cls

        # Raw NAME/VALUE/TYPE properties exactly as produced by the parser.
        # JSON serialization, the py-source renderer and __eq__ all use these,
        # so nothing is ever lost.  The public members below (name/value/
        # value_type) may be overridden by subclasses with derived, more useful
        # values (e.g. TypeNode.name is the resolved type name).
        self.raw_name: Optional[str] = name
        self.raw_value: Any = value
        self.raw_value_type: Optional[str] = value_type
        self.name: Optional[str] = name
        self.value: Any = value
        self.value_type: Optional[str] = value_type

        self.props: Dict[str, Any] = dict(props) if props else {}
        self.children: List[AstNode] = list(children) if children else []

        # Convenience views of the raw properties (kept in props as well).
        self.filename: Optional[str] = self.props.get('FILENAME')
        self.lineno: Optional[int] = self.props.get('LINENO')
        self.position: Optional[int] = self.props.get('POSITION')
        self.errors: Any = self.props.get('ERRORS', [])
        self.warnings: Any = self.props.get('WARNINGS', [])

        # Child views.
        self.special_comments: List[SpecialCommentNode] = self.GetAll('SpecialComment')
        self.error_nodes: List[AstNode] = self.GetAll('Error')

    # ------------------------------------------------------------------
    # Generic helpers (operate on the raw data)
    # ------------------------------------------------------------------
    def GetOne(self, cls: str) -> Optional[AstNode]:
        """Return the first child of the given node class, or None."""
        for child in self.children:
            if child.cls == cls:
                return child
        return None

    def GetAll(self, cls: str) -> List[AstNode]:
        """Return every child of the given node class."""
        return [child for child in self.children if child.cls == cls]

    def GetProperty(self, key: str, default: Any = None) -> Any:
        return self.props.get(key, default)

    def HasFlag(self, key: str) -> bool:
        """Boolean property (extended attribute flag) lookup."""
        return bool(self.props.get(key))

    def __eq__(self, other: object) -> bool:
        if not isinstance(other, AstNode):
            return NotImplemented
        return (self.cls == other.cls and self.raw_name == other.raw_name
                and self.raw_value == other.raw_value
                and self.raw_value_type == other.raw_value_type
                and self.props == other.props and self.children == other.children)

    def __repr__(self) -> str:
        return '%s(name=%r, children=%d)' % (type(self).__name__, self.name,
                                             len(self.children))


#
# Typed node classes
#
# One plain class per AST node kind produced by idl_parser.py, in the style
# of InterfaceDef in json_gen_cpp/gen_json_binding.py: __init__ takes the
# raw data and assigns concrete member attributes (e.g. iface.partial,
# attr.type, op.arguments) that generators can use directly.
#

class FileNode(AstNode):
    """Root node of one parsed .idl file (the File production)."""

    def __init__(self, cls: str = 'File', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(FileNode, self).__init__(cls, name, value, value_type, props,
                                       children)
        self.definitions = [child for child in self.children
                            if child.cls != 'SpecialComment']


class ASTRootNode(AstNode):
    """Combined AST node produced by idl_parser's main() (AST production)."""

    def __init__(self, cls: str = 'AST', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ASTRootNode, self).__init__(cls, name, value, value_type, props,
                                          children)
        self.files = self.GetAll('File')


class InterfaceNode(AstNode):
    """Interface / interface mixin / callback interface definition."""

    def __init__(self, cls: str = 'Interface', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(InterfaceNode, self).__init__(cls, name, value, value_type, props,
                                            children)
        self.partial = self.HasFlag('PARTIAL')
        self.mixin = self.HasFlag('MIXIN')
        self.callback = self.HasFlag('CALLBACK')
        self.inherit = self.GetOne('Inherit')
        self.ext_attributes = _ExtAttributeList(self)
        class_name = GetExtAttrValue(self, "ImplementedAs")
        self.class_name = class_name if class_name else self.name
        self.consts = self.GetAll('Const')
        self.attributes = self.GetAll('Attribute')
        self.operations = self.GetAll('Operation')
        self.constructors = self.GetAll('Constructor')
        self.stringifiers = self.GetAll('Stringifier')
        self.iterables = self.GetAll('Iterable')
        self.async_iterables = self.GetAll('AsyncIterable')
        self.maplikes = self.GetAll('Maplike')
        self.setlikes = self.GetAll('Setlike')
        self.members = [child for child in self.children
                        if child.cls not in ('Inherit', 'ExtAttributes',
                                             'SpecialComment')]


class NamespaceNode(AstNode):
    """Namespace definition."""

    def __init__(self, cls: str = 'Namespace', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(NamespaceNode, self).__init__(cls, name, value, value_type, props,
                                            children)
        self.partial = self.HasFlag('PARTIAL')
        self.ext_attributes = _ExtAttributeList(self)
        self.consts = self.GetAll('Const')
        self.attributes = self.GetAll('Attribute')
        self.operations = self.GetAll('Operation')
        self.members = [child for child in self.children
                        if child.cls not in ('ExtAttributes', 'SpecialComment')]


class DictionaryNode(AstNode):
    """Dictionary definition."""

    def __init__(self, cls: str = 'Dictionary', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(DictionaryNode, self).__init__(cls, name, value, value_type, props,
                                             children)
        self.partial = self.HasFlag('PARTIAL')
        self.inherit = self.GetOne('Inherit')
        self.keys = self.GetAll('Key')
        self.ext_attributes = _ExtAttributeList(self)


class EnumNode(AstNode):
    """Enum definition; items holds the EnumItemNode list."""

    def __init__(self, cls: str = 'Enum', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(EnumNode, self).__init__(cls, name, value, value_type, props,
                                       children)
        self.items = self.GetAll('EnumItem')
        self.ext_attributes = _ExtAttributeList(self)


class TypedefNode(AstNode):
    """Typedef definition."""

    def __init__(self, cls: str = 'Typedef', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(TypedefNode, self).__init__(cls, name, value, value_type, props,
                                          children)
        self.type = self.GetOne('Type')
        self.ext_attributes = _ExtAttributeList(self)


class IncludesNode(AstNode):
    """X includes Y statement; name is X, reference is Y."""

    def __init__(self, cls: str = 'Includes', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(IncludesNode, self).__init__(cls, name, value, value_type, props,
                                           children)
        self.reference = self.props.get('REFERENCE')


class CallbackNode(AstNode):
    """callback X = ReturnType(ArgumentList); definition."""

    def __init__(self, cls: str = 'Callback', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(CallbackNode, self).__init__(cls, name, value, value_type, props,
                                           children)
        self.type = self.GetOne('Type')
        self.arguments = _ArgumentList(self)
        self.arguments_node = self.GetOne('Arguments')
        self.ext_attributes = _ExtAttributeList(self)


class ErrorNode(AstNode):
    """Parse error recovery node; message is the parser error text."""

    def __init__(self, cls: str = 'Error', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ErrorNode, self).__init__(cls, name, value, value_type, props,
                                        children)
        self.message = self.name
        self.prod = self.props.get('PROD')
        self.line = self.props.get('LINENO')
        self.error_position = self.props.get('POSITION')


class ConstNode(AstNode):
    """const T name = value; -- type is PrimitiveTypeNode or TyperefNode,
    value/value_type carry the constant literal."""

    def __init__(self, cls: str = 'Const', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ConstNode, self).__init__(cls, name, value, value_type, props,
                                        children)
        self.type = self.GetOne('PrimitiveType') or self.GetOne('Typeref')
        value_node = self.GetOne('Value')
        self.value = value_node.value if value_node else None
        self.value_type = value_node.value_type if value_node else None


class OperationNode(AstNode):
    """Interface member operation (method)."""

    def __init__(self, cls: str = 'Operation', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(OperationNode, self).__init__(cls, name, value, value_type, props,
                                            children)
        self.return_type = self.GetOne('Type')
        self.arguments = _ArgumentList(self)
        self.arguments_node = self.GetOne('Arguments')
        self.static = self.HasFlag('STATIC')
        self.getter = self.HasFlag('GETTER')
        self.setter = self.HasFlag('SETTER')
        self.deleter = self.HasFlag('DELETER')
        self.ext_attributes = _ExtAttributeList(self)


class AttributeNode(AstNode):
    """Interface member attribute (property)."""

    def __init__(self, cls: str = 'Attribute', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(AttributeNode, self).__init__(cls, name, value, value_type, props,
                                            children)
        self.type = self.GetOne('Type')
        self.readonly = self.HasFlag('READONLY')
        self.inherit = self.HasFlag('INHERIT')
        self.static = self.HasFlag('STATIC')
        self.ext_attributes = _ExtAttributeList(self)


class ConstructorNode(AstNode):
    """constructor(ArgumentList); interface member."""

    def __init__(self, cls: str = 'Constructor', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ConstructorNode, self).__init__(cls, name, value, value_type, props,
                                              children)
        self.arguments = _ArgumentList(self)
        self.arguments_node = self.GetOne('Arguments')
        self.ext_attributes = _ExtAttributeList(self)


class StringifierNode(AstNode):
    """stringifier; member holds the optional Operation/Attribute it delegates
    to (None for a bare stringifier)."""

    def __init__(self, cls: str = 'Stringifier', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(StringifierNode, self).__init__(cls, name, value, value_type, props,
                                              children)
        self.member = self.GetOne('Operation') or self.GetOne('Attribute')


class IterableNode(AstNode):
    """iterable<KeyType, ValueType>; key_type is None for value iterables."""

    def __init__(self, cls: str = 'Iterable', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(IterableNode, self).__init__(cls, name, value, value_type, props,
                                           children)
        types = self.GetAll('Type')
        self.key_type = types[0] if types else None
        self.value_type = types[1] if len(types) > 1 else None
        self.ext_attributes = _ExtAttributeList(self)


class AsyncIterableNode(AstNode):
    """async iterable<KeyType, ValueType>(ArgumentList);."""

    def __init__(self, cls: str = 'AsyncIterable', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(AsyncIterableNode, self).__init__(cls, name, value, value_type,
                                                props, children)
        types = self.GetAll('Type')
        self.key_type = types[0] if types else None
        self.value_type = types[1] if len(types) > 1 else None
        self.arguments = _ArgumentList(self)
        self.arguments_node = self.GetOne('Arguments')
        self.ext_attributes = _ExtAttributeList(self)


class MaplikeNode(AstNode):
    """maplike<KeyType, ValueType>;."""

    def __init__(self, cls: str = 'Maplike', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(MaplikeNode, self).__init__(cls, name, value, value_type, props,
                                          children)
        types = self.GetAll('Type')
        self.key_type = types[0] if types else None
        self.value_type = types[1] if len(types) > 1 else None
        self.readonly = self.HasFlag('READONLY')
        self.ext_attributes = _ExtAttributeList(self)


class SetlikeNode(AstNode):
    """setlike<ValueType>;."""

    def __init__(self, cls: str = 'Setlike', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(SetlikeNode, self).__init__(cls, name, value, value_type, props,
                                          children)
        self.value_type = self.GetOne('Type')
        self.readonly = self.HasFlag('READONLY')
        self.ext_attributes = _ExtAttributeList(self)


class InheritNode(AstNode):
    """: Parent inheritance clause; name is the parent interface name."""

    def __init__(self, cls: str = 'Inherit', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(InheritNode, self).__init__(cls, name, value, value_type, props,
                                          children)


class KeyNode(AstNode):
    """Dictionary member."""

    def __init__(self, cls: str = 'Key', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(KeyNode, self).__init__(cls, name, value, value_type, props,
                                      children)
        self.type = self.GetOne('Type')
        self.default = self.GetOne('Default')
        self.required = self.HasFlag('REQUIRED')
        self.ext_attributes = _ExtAttributeList(self)


class TypeNode(AstNode):
    """A Web IDL type wrapper.

    name is the resolved type name string: the primitive / string type name
    ('long', 'unsigned long long', 'DOMString', ...), the typeref identifier,
    or the kind name for compound types ('any', 'undefined', 'Promise',
    'sequence', 'FrozenArray', 'ObservableArray', 'record', 'union').
    inner is the wrapped node (PrimitiveTypeNode / StringTypeNode /
    TyperefNode / AnyNode / ...), nullable and ext_attributes carry the
    '?' and [ExtAttrs] annotations.
    """

    def __init__(self, cls: str = 'Type', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(TypeNode, self).__init__(cls, name, value, value_type, props,
                                       children)
        self.nullable = self.HasFlag('NULLABLE')
        self.ext_attributes = _ExtAttributeList(self)
        self.inner = None
        for child in self.children:
            if child.cls != 'ExtAttributes':
                self.inner = child
                break

        self.is_primitive = bool(self.inner) and self.inner.cls == 'PrimitiveType'
        self.is_string_type = bool(self.inner) and self.inner.cls == 'StringType'
        self.is_typeref = bool(self.inner) and self.inner.cls == 'Typeref'
        self.is_any = bool(self.inner) and self.inner.cls == 'Any'
        self.is_undefined = bool(self.inner) and self.inner.cls == 'Undefined'
        self.is_sequence = bool(self.inner) and self.inner.cls == 'Sequence'
        self.is_frozen_array = bool(self.inner) and self.inner.cls == 'FrozenArray'
        self.is_observable_array = (bool(self.inner)
                                    and self.inner.cls == 'ObservableArray')
        self.is_record = bool(self.inner) and self.inner.cls == 'Record'
        self.is_union = bool(self.inner) and self.inner.cls == 'UnionType'
        self.is_promise = bool(self.inner) and self.inner.cls == 'Promise'

        if self.is_primitive or self.is_string_type or self.is_typeref:
            self.name = self.inner.name
        elif self.is_any:
            self.name = 'any'
        elif self.is_undefined:
            self.name = 'undefined'
        elif self.is_promise:
            self.name = 'Promise'
        elif self.is_sequence:
            self.name = 'sequence'
        elif self.is_frozen_array:
            self.name = 'FrozenArray'
        elif self.is_observable_array:
            self.name = 'ObservableArray'
        elif self.is_record:
            self.name = 'record'
        elif self.is_union:
            self.name = 'union'
        else:
            self.name = None


class PrimitiveTypeNode(AstNode):
    """Built-in primitive type; name is the type text ('long', 'unsigned long
    long', 'boolean', ...), unrestricted is True for unrestricted float."""

    def __init__(self, cls: str = 'PrimitiveType', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(PrimitiveTypeNode, self).__init__(cls, name, value, value_type,
                                                props, children)
        self.unrestricted = self.HasFlag('UNRESTRICTED')


class StringTypeNode(AstNode):
    """String type; name is 'DOMString' / 'ByteString' / 'USVString'."""

    def __init__(self, cls: str = 'StringType', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(StringTypeNode, self).__init__(cls, name, value, value_type, props,
                                             children)


class TyperefNode(AstNode):
    """Reference to a named interface / typedef / dictionary; name is the
    identifier."""

    def __init__(self, cls: str = 'Typeref', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(TyperefNode, self).__init__(cls, name, value, value_type, props,
                                          children)


class AnyNode(AstNode):
    """The 'any' type."""

    def __init__(self, cls: str = 'Any', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(AnyNode, self).__init__(cls, name, value, value_type, props,
                                      children)


class UndefinedNode(AstNode):
    """The 'undefined' type."""

    def __init__(self, cls: str = 'Undefined', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(UndefinedNode, self).__init__(cls, name, value, value_type, props,
                                            children)


class PromiseNode(AstNode):
    """Promise<T>; name is 'Promise', type is the wrapped TypeNode."""

    def __init__(self, cls: str = 'Promise', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(PromiseNode, self).__init__(cls, name, value, value_type, props,
                                          children)
        self.type = self.GetOne('Type')


class SequenceNode(AstNode):
    """sequence<T>; type is the wrapped TypeNode."""

    def __init__(self, cls: str = 'Sequence', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(SequenceNode, self).__init__(cls, name, value, value_type, props,
                                           children)
        self.type = self.GetOne('Type')


class FrozenArrayNode(AstNode):
    """FrozenArray<T>; type is the wrapped TypeNode."""

    def __init__(self, cls: str = 'FrozenArray', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(FrozenArrayNode, self).__init__(cls, name, value, value_type, props,
                                              children)
        self.type = self.GetOne('Type')


class ObservableArrayNode(AstNode):
    """ObservableArray<T>; type is the wrapped TypeNode."""

    def __init__(self, cls: str = 'ObservableArray', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ObservableArrayNode, self).__init__(cls, name, value, value_type,
                                                  props, children)
        self.type = self.GetOne('Type')


class RecordNode(AstNode):
    """record<KeyType, ValueType>; key_type is the StringTypeNode, value_type
    the wrapped TypeNode."""

    def __init__(self, cls: str = 'Record', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(RecordNode, self).__init__(cls, name, value, value_type, props,
                                         children)
        self.key_type = self.GetOne('StringType')
        self.value_type = self.GetOne('Type')


class UnionTypeNode(AstNode):
    """(A or B or ...); members is the flat list of member TypeNodes."""

    def __init__(self, cls: str = 'UnionType', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(UnionTypeNode, self).__init__(cls, name, value, value_type, props,
                                            children)
        self.members = self.GetAll('Type')


class ArgumentsNode(AstNode):
    """Argument list wrapper; arguments is the flat list of ArgumentNode."""

    def __init__(self, cls: str = 'Arguments', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ArgumentsNode, self).__init__(cls, name, value, value_type, props,
                                            children)
        self.arguments = [child for child in self.children
                          if child.cls == 'Argument']


class ArgumentNode(AstNode):
    """Function / constructor / callback argument."""

    def __init__(self, cls: str = 'Argument', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ArgumentNode, self).__init__(cls, name, value, value_type, props,
                                           children)
        self.type = self.GetOne('Type')
        self.optional = self.HasFlag('OPTIONAL')
        # The parser wraps a '...' marker in a nested Argument child carrying
        # the ELLIPSIS flag (e.g. "void foo(long... items)").
        self.ellipsis = (self.HasFlag('ELLIPSIS')
                         or self.GetOne('Argument') is not None)
        self.default = self.GetOne('Default')
        # Argument-level extended attributes (type-level ones live on
        # self.type.ext_attributes).
        self.ext_attributes = _ExtAttributeList(self)


class DefaultNode(AstNode):
    """Default value clause; value/value_type carry the literal, e.g.
    value_type='sequence', value='[]' or value_type='DOMString', value='Foo'."""

    def __init__(self, cls: str = 'Default', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(DefaultNode, self).__init__(cls, name, value, value_type, props,
                                          children)


class ValueNode(AstNode):
    """Constant literal; value/value_type carry the literal, e.g.
    value_type='float', value='3.14159' or value_type='boolean', value=True."""

    def __init__(self, cls: str = 'Value', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ValueNode, self).__init__(cls, name, value, value_type, props,
                                        children)


class ExtAttributesNode(AstNode):
    """Extended attribute list wrapper; attributes is the flat list of
    ExtAttributeNode."""

    def __init__(self, cls: str = 'ExtAttributes', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ExtAttributesNode, self).__init__(cls, name, value, value_type,
                                                props, children)
        self.attributes = [child for child in self.children
                           if child.cls == 'ExtAttribute']


class ExtAttributeNode(AstNode):
    """One [Name], [Name=Value], [Name(Args)] or [Name=Call(Args)] extended
    attribute.  value is a string, a list of strings (IdentList / string
    list), or None; arguments holds the ArgumentList form and call the
    [Name=Call(Args)] form."""

    def __init__(self, cls: str = 'ExtAttribute', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(ExtAttributeNode, self).__init__(cls, name, value, value_type,
                                               props, children)
        self.arguments = _ArgumentList(self)
        self.arguments_node = self.GetOne('Arguments')
        self.call = self.GetOne('Call')


class CallNode(AstNode):
    """The Call part of [Name=Call(Args)]; name is the callee identifier."""

    def __init__(self, cls: str = 'Call', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(CallNode, self).__init__(cls, name, value, value_type, props,
                                       children)
        self.arguments = _ArgumentList(self)
        self.arguments_node = self.GetOne('Arguments')


class EnumItemNode(AstNode):
    """One enum value; name is the string literal value."""

    def __init__(self, cls: str = 'EnumItem', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(EnumItemNode, self).__init__(cls, name, value, value_type, props,
                                           children)


class SpecialCommentNode(AstNode):
    """/** ... */ comment node; name is the extracted comment text."""

    def __init__(self, cls: str = 'SpecialComment', name: Optional[str] = None,
                 value: Any = None, value_type: Optional[str] = None,
                 props: Optional[Dict[str, Any]] = None,
                 children: Optional[List[AstNode]] = None) -> None:
        super(SpecialCommentNode, self).__init__(cls, name, value, value_type,
                                                 props, children)


#
# Registry: parser node kind -> typed class
#
NODE_CLASSES = {
    'File': FileNode,
    'AST': ASTRootNode,
    'Interface': InterfaceNode,
    'Namespace': NamespaceNode,
    'Dictionary': DictionaryNode,
    'Enum': EnumNode,
    'Typedef': TypedefNode,
    'Includes': IncludesNode,
    'Callback': CallbackNode,
    'Error': ErrorNode,
    'Const': ConstNode,
    'Operation': OperationNode,
    'Attribute': AttributeNode,
    'Constructor': ConstructorNode,
    'Stringifier': StringifierNode,
    'Iterable': IterableNode,
    'AsyncIterable': AsyncIterableNode,
    'Maplike': MaplikeNode,
    'Setlike': SetlikeNode,
    'Inherit': InheritNode,
    'Key': KeyNode,
    'Type': TypeNode,
    'PrimitiveType': PrimitiveTypeNode,
    'StringType': StringTypeNode,
    'Typeref': TyperefNode,
    'Any': AnyNode,
    'Undefined': UndefinedNode,
    'Promise': PromiseNode,
    'Sequence': SequenceNode,
    'FrozenArray': FrozenArrayNode,
    'ObservableArray': ObservableArrayNode,
    'Record': RecordNode,
    'UnionType': UnionTypeNode,
    'Arguments': ArgumentsNode,
    'Argument': ArgumentNode,
    'Default': DefaultNode,
    'Value': ValueNode,
    'ExtAttributes': ExtAttributesNode,
    'ExtAttribute': ExtAttributeNode,
    'Call': CallNode,
    'EnumItem': EnumItemNode,
    'SpecialComment': SpecialCommentNode,
}

NODE_CLASS_NAMES = {cls: node_type.__name__ for cls, node_type in NODE_CLASSES.items()}


#
# IDLNode -> typed AST conversion
#
def idl_node_to_ast(node: IDLNode) -> AstNode:
    """Convert an idl_parser IDLNode tree into typed AstNode objects.

    Complete conversion: the node kind, the NAME/VALUE/TYPE properties, every
    other property (flags, location, diagnostics, REFERENCE, ...) and every
    child node are preserved.
    """
    props = dict(node.GetProperties())
    name = props.pop('NAME', None)
    value = props.pop('VALUE', None)
    value_type = props.pop('TYPE', None)
    children = [idl_node_to_ast(child) for child in node.GetChildren()]

    cls = node.GetClass()
    node_type = NODE_CLASSES.get(cls)
    if node_type is None:
        raise ValueError('Unknown IDL node class %r -- add it to NODE_CLASSES '
                         'in idl_ast.py.' % cls)
    return node_type(cls=cls, name=name, value=value, value_type=value_type,
                     props=props, children=children)


#
# JSON serialization
#
def ast_to_json(node: AstNode) -> Dict[str, Any]:
    """Serialize an AstNode tree into a JSON-serializable dict."""
    return {
        'class': node.cls,
        'name': node.raw_name,
        'value': node.raw_value,
        'value_type': node.raw_value_type,
        'props': node.props,
        'children': [ast_to_json(child) for child in node.children],
    }


def json_to_ast(data: Dict[str, Any]) -> AstNode:
    """Rebuild an AstNode tree from the dict produced by ast_to_json()."""
    cls = data['class']
    node_type = NODE_CLASSES.get(cls)
    if node_type is None:
        raise ValueError('Unknown IDL node class %r in JSON data.' % cls)
    return node_type(cls=cls, name=data.get('name'), value=data.get('value'),
                     value_type=data.get('value_type'),
                     props=dict(data.get('props', {})),
                     children=[json_to_ast(child) for child in data.get('children', [])])


def ast_to_json_text(node: AstNode, indent: int = 2) -> str:
    """Render an AstNode tree as formatted JSON text."""
    return json.dumps(ast_to_json(node), indent=indent, ensure_ascii=False)


#
# Python source rendering ("py class format")
#
def ast_to_py_source(node: AstNode, var_name: str = 'AST') -> str:
    """Render an AstNode tree as executable Python source.

    The output is a module that imports the typed classes from idl_ast and
    assigns ``var_name`` to the root node, e.g.::

        from idl_ast import FileNode, InterfaceNode, ...

        AST = FileNode(
            name='test.idl',
            props={...},
            children=[
                InterfaceNode(
                    name='Test',
                    ...
                ),
            ],
        )
    """
    used = set()

    def emit(node: AstNode, level: int) -> str:
        cls_name = NODE_CLASS_NAMES[node.cls]
        used.add(cls_name)
        pad = '    ' * level
        args = []
        if node.raw_name is not None:
            args.append('name=%s' % repr(node.raw_name))
        if node.raw_value is not None:
            args.append('value=%s' % repr(node.raw_value))
        if node.raw_value_type is not None:
            args.append('value_type=%s' % repr(node.raw_value_type))
        if node.props:
            args.append('props=%s' % repr(node.props))
        if not node.children:
            return '%s%s(%s),' % (pad, cls_name, ', '.join(args))

        lines = ['%s%s(' % (pad, cls_name)]
        for arg in args:
            lines.append('%s    %s,' % (pad, arg))
        lines.append('%s    children=[' % pad)
        for child in node.children:
            lines.append(emit(child, level + 2))
        lines.append('%s    ],' % pad)
        lines.append('%s),' % pad)
        return '\n'.join(lines)

    body = emit(node, 0).rstrip(',')
    imports = '\n'.join('    %s,' % name for name in sorted(used))
    header = (
            '# -*- coding: utf-8 -*-\n'
            '# Generated by idl_ast.py -- DO NOT EDIT.\n'
            '"""IDL AST rendered as typed Python classes (see idl_ast.py)."""\n\n'
            'from idl_ast import (\n%s\n)\n\n\n' % imports)
    return '%s%s = %s\n' % (header, var_name, body)


#
# Completeness checking
#
_BUILD_CALL_RE = re.compile(
    r"Build(?:Named|Production|SpecialComment)\(\s*'([A-Za-z]+)'")

# Node kinds built through a variable, e.g. "cls = 'Sequence'".
_CLS_ASSIGN_RE = re.compile(r"cls\s*=\s*'([A-Za-z]+)'")

# Node kinds built outside of Build* calls.
_EXTRA_NODE_KINDS = ('File', 'AST', 'Error')


def check_parser_completeness(
        parser_path: Optional[str] = None) -> Tuple[List[str], List[str]]:
    """Verify NODE_CLASSES covers every node kind the parser can produce.

    Statically scans idl_parser.py for BuildNamed/BuildProduction/
    BuildSpecialComment calls and checks each resulting node kind against the
    registry.  Returns (unknown_kinds, registered_but_unused) where
    unknown_kinds is a sorted list of parser node kinds missing from
    NODE_CLASSES.
    """
    if parser_path is None:
        parser_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                   'idl_parser', 'idl_parser.py')
    with open(parser_path, encoding='utf-8') as fileobject:
        source = fileobject.read()

    # Skip the module/class docstring, which contains illustrative (non
    # grammar) Build* sample calls such as BuildProduction('NodeType', ...).
    class_start = source.find('class IDLParser(object):')
    if class_start >= 0:
        source = source[class_start:]

    produced = set(_EXTRA_NODE_KINDS)
    produced.update(_BUILD_CALL_RE.findall(source))
    produced.update(_CLS_ASSIGN_RE.findall(source))

    unknown = sorted(kind for kind in produced if kind not in NODE_CLASSES)
    unused = sorted(kind for kind in NODE_CLASSES if kind not in produced)
    return unknown, unused


#
# Command line tool
#
def _ParseIDLFile(parser, filename):
    from idl_parser.idl_parser import ParseFile
    return ParseFile(parser, filename)


def main(argv: Optional[List[str]] = None) -> int:
    arg_parser = argparse.ArgumentParser(
        description='Convert IDL files to JSON and/or typed Python class AST.')
    arg_parser.add_argument('files', nargs='*',
                            help='.idl file(s) or director(y/ies) to parse')
    arg_parser.add_argument('--json-dir', metavar='DIR',
                            help='write <name>.json (JSON AST) per input file')
    arg_parser.add_argument('--py-dir', metavar='DIR',
                            help='write <name>_ast.py (typed classes) per input file')
    arg_parser.add_argument('--dump', action='store_true',
                            help='print the JSON AST to stdout')
    arg_parser.add_argument('--check', action='store_true',
                            help='verify conversion completeness and exit')
    args = arg_parser.parse_args(argv)

    if not args.files and not args.check:
        arg_parser.error('at least one input file is required')

    filenames = []
    for path in args.files:
        if os.path.isdir(path):
            # 支持 .idl 与 .webidl 两种 Web IDL 源文件后缀。
            for pattern in ('*.idl', '*.webidl'):
                filenames.extend(sorted(glob.glob(os.path.join(path, pattern))))
        else:
            filenames.append(path)

    if args.check:
        unknown, unused = check_parser_completeness()
        if unknown:
            sys.stderr.write('Missing node classes in NODE_CLASSES: %s\n' % ', '.join(unknown))
            return 1
        print('Registry covers all %d parser node kinds '
              '(registered-but-unused: %s).' % (len(NODE_CLASSES), ', '.join(unused) or 'none'))

    from idl_parser.idl_lexer import IDLLexer
    from idl_parser.idl_parser import IDLParser
    parser = IDLParser(IDLLexer(), mute_error=True)

    exit_code = 0
    for filename in filenames:
        filenode = _ParseIDLFile(parser, filename)
        if filenode is None:
            sys.stderr.write('Failed to parse %s.\n' % filename)
            exit_code = 1
            continue
        try:
            ast = idl_node_to_ast(filenode)
        except ValueError as e:
            sys.stderr.write('%s: %s\n' % (filename, e))
            exit_code = 1
            continue

        stem = os.path.splitext(os.path.basename(filename))[0]
        if args.json_dir:
            os.makedirs(args.json_dir, exist_ok=True)
            # <name>.idl.json -- e.g. test.idl -> test.idl.json -- so the AST dump
            # can never be confused with a json_gen_cpp interface definition.
            out_path = os.path.join(args.json_dir, os.path.basename(filename) + '.json')
            with open(out_path, 'w', encoding='utf-8') as out:
                out.write(ast_to_json_text(ast))
                out.write('\n')
            print('Wrote %s' % out_path)
        if args.py_dir:
            os.makedirs(args.py_dir, exist_ok=True)
            out_path = os.path.join(args.py_dir, stem + '_ast.py')
            with open(out_path, 'w', encoding='utf-8') as out:
                out.write(ast_to_py_source(ast))
            print('Wrote %s' % out_path)
        if args.dump or (not args.json_dir and not args.py_dir and not args.check):
            print(ast_to_json_text(ast))

    return exit_code


if __name__ == '__main__':
    sys.exit(main(sys.argv[1:]))
