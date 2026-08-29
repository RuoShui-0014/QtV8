#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Tests for idl_ast.py.

Verifies that the complete IDL AST produced by idl_parser converts
losslessly into the JSON format and the typed Python class format:

* every node kind the parser grammar can produce is registered
* NO DATA IS LOST: a parallel walk of the raw parser tree and the typed
  model proves every property and every child is preserved
* the typed member attributes (InterfaceDef style) match the raw data
* JSON serialization round-trips back to an equal model
* the rendered Python source compiles and evaluates to an equal model
"""

import glob
import json
import os
import sys
import unittest

# Make the tool directory importable regardless of the invocation cwd.
TOOL_DIR = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, TOOL_DIR)

import idl_ast
from idl_ast import (NODE_CLASSES, ast_to_json, ast_to_py_source,
                     check_parser_completeness, idl_node_to_ast,
                     json_to_ast)

from idl_parser.idl_lexer import IDLLexer
from idl_parser.idl_node import IDLNode
from idl_parser.idl_parser import IDLParser, ParseFile


def _CorpusFiles():
  """All .idl files exercised by the parser tests."""
  return sorted(glob.glob(os.path.join(TOOL_DIR, 'idl_parser',
                                       'test_parser', '*_web.idl')))


def _ParseAll(parser):
  """Parse the whole corpus, returning (filename, filenode) pairs."""
  out = []
  for filename in _CorpusFiles():
    filenode = ParseFile(parser, filename)
    out.append((filename, filenode))
  return out


class TestRegistryCompleteness(unittest.TestCase):

  def testRegistryCoversParserProductions(self):
    """Every node kind the parser can build is registered."""
    unknown, _ = check_parser_completeness()
    self.assertEqual([], unknown,
                     'Parser node kinds missing from NODE_CLASSES: %s' %
                     ', '.join(unknown))

  def testRegistryClassesImportable(self):
    """Every registered class is exported by the idl_ast module."""
    for node_type in NODE_CLASSES.values():
      self.assertTrue(hasattr(idl_ast, node_type.__name__),
                      'Class %s not importable from idl_ast.' %
                      node_type.__name__)

  def testUnknownNodeKindRejected(self):
    node = IDLNode('BogusKind', 'f.idl', 1, 0)
    with self.assertRaises(ValueError):
      idl_node_to_ast(node)


class TestConversionCompleteness(unittest.TestCase):

  def setUp(self):
    self.parser = IDLParser(IDLLexer(), mute_error=True)

  def testAllCorpusFilesConvert(self):
    """Every corpus file converts; all encountered kinds are registered."""
    for filename, filenode in _ParseAll(self.parser):
      self.assertIsNotNone(filenode, 'Failed to parse %s.' % filename)
      model = idl_node_to_ast(filenode)
      self.assertEqual('File', model.cls, filename)

      # Walk the whole tree; idl_node_to_ast already raises on unknown kinds,
      # but also assert the kind matches the typed class registry.
      stack = [model]
      while stack:
        node = stack.pop()
        self.assertIn(node.cls, NODE_CLASSES,
                      'Unknown kind %r in %s.' % (node.cls, filename))
        self.assertIs(NODE_CLASSES[node.cls], type(node))
        stack.extend(node.children)

  def testNoDataLoss(self):
    """Parallel walk: every property and every child is preserved.

    Walks the raw parser tree and the typed model side by side and asserts
    that the model keeps the exact node kind, NAME/VALUE/TYPE properties,
    all remaining properties and the same number of ordered children at
    every level.
    """
    for filename, filenode in _ParseAll(self.parser):
      model = idl_node_to_ast(filenode)

      raw_stack = [filenode]
      model_stack = [model]
      while raw_stack:
        raw = raw_stack.pop()
        node = model_stack.pop()
        self.assertEqual(raw.GetClass(), node.cls, filename)

        raw_props = raw.GetProperties()
        # raw_name/raw_value/raw_value_type keep the parser's exact
        # NAME/VALUE/TYPE properties for every node kind (the public
        # name/value/value_type members may be derived, e.g. TypeNode.name).
        self.assertEqual(raw_props.get('NAME'), node.raw_name, filename)
        self.assertEqual(raw_props.get('VALUE'), node.raw_value, filename)
        self.assertEqual(raw_props.get('TYPE'), node.raw_value_type, filename)

        # All remaining properties must be kept verbatim.
        kept = {k: v for k, v in raw_props.items()
                if k not in ('NAME', 'VALUE', 'TYPE')}
        self.assertEqual(kept, node.props, filename)

        raw_children = raw.GetChildren()
        self.assertEqual(len(raw_children), len(node.children), filename)
        raw_stack.extend(raw_children)
        model_stack.extend(node.children)
      self.assertEqual([], model_stack)

  def testJsonRoundTrip(self):
    """ast_to_json -> json -> json_to_ast reproduces the exact model."""
    for _, filenode in _ParseAll(self.parser):
      model = idl_node_to_ast(filenode)
      data = ast_to_json(model)
      # Must be plain JSON data.
      json.dumps(data)
      restored = json_to_ast(json.loads(json.dumps(data)))
      self.assertEqual(model, restored)

  def testPySourceRoundTrip(self):
    """ast_to_py_source output compiles and evaluates to the exact model."""
    for filename, filenode in _ParseAll(self.parser):
      model = idl_node_to_ast(filenode)
      source = ast_to_py_source(model)
      try:
        compiled = compile(source, '<idl_ast_test:%s>' % os.path.basename(filename),
                           'exec')
      except SyntaxError as e:
        self.fail('Generated source for %s does not compile: %s\n%s' %
                  (filename, e, source))
      namespace = {}
      exec(compiled, namespace)  # pylint: disable=exec-used
      self.assertIn('AST', namespace)
      self.assertEqual(model, namespace['AST'])


class TestMemberDerivation(unittest.TestCase):
  """The InterfaceDef-style member attributes must match the raw data."""

  def setUp(self):
    self.parser = IDLParser(IDLLexer(), mute_error=True)
    self.model = idl_node_to_ast(
        ParseFile(self.parser, os.path.join(TOOL_DIR, 'idl_parser',
                                            'test_parser', 'interface_web.idl')))

  def _Walk(self):
    stack = [self.model]
    while stack:
      node = stack.pop()
      yield node
      stack.extend(node.children)

  def testTypeNameResolution(self):
    """TypeNode.name resolves the wrapped type for every kind."""
    for node in self._Walk():
      if node.cls != 'Type':
        continue
      inner = node.inner
      if inner is None:
        continue
      if inner.cls == 'Error':
        # Error recovery node inside a broken type: no resolution.
        self.assertIsNone(node.name)
        continue
      expected = inner.name
      if inner.cls in ('Any', 'Undefined'):
        expected = {'Any': 'any', 'Undefined': 'undefined'}[inner.cls]
      elif inner.cls == 'Promise':
        expected = 'Promise'
      elif inner.cls == 'Sequence':
        expected = 'sequence'
      elif inner.cls == 'FrozenArray':
        expected = 'FrozenArray'
      elif inner.cls == 'ObservableArray':
        expected = 'ObservableArray'
      elif inner.cls == 'Record':
        expected = 'record'
      elif inner.cls == 'UnionType':
        expected = 'union'
      self.assertEqual(expected, node.name)

  def testExtAttributesFlattened(self):
    """ext_attributes member equals the wrapper's children (nothing lost)."""
    for node in self._Walk():
      if not hasattr(node, 'ext_attributes'):
        continue
      wrapper = node.GetOne('ExtAttributes')
      expected = list(wrapper.children) if wrapper else []
      self.assertEqual(expected, node.ext_attributes)
      for attr in node.ext_attributes:
        self.assertEqual('ExtAttribute', attr.cls)

  def testArgumentsFlattened(self):
    """arguments member equals the Arguments wrapper's Argument children."""
    for node in self._Walk():
      if node.cls not in ('Operation', 'Constructor', 'Callback',
                          'AsyncIterable', 'ExtAttribute', 'Call'):
        continue
      wrapper = node.GetOne('Arguments')
      expected = ([child for child in wrapper.children if child.cls == 'Argument']
                  if wrapper else [])
      self.assertEqual(expected, node.arguments)

  def testFlagsMatchProps(self):
    """Boolean member flags mirror the raw props."""
    for node in self._Walk():
      for flag in ('PARTIAL', 'MIXIN', 'CALLBACK', 'READONLY', 'STATIC',
                   'INHERIT', 'OPTIONAL', 'REQUIRED', 'NULLABLE',
                   'UNRESTRICTED', 'ELLIPSIS', 'GETTER', 'SETTER', 'DELETER'):
        if flag in node.props:
          self.assertEqual(bool(node.props[flag]), node.HasFlag(flag))


class TestSemanticAccessors(unittest.TestCase):
  """Semantic accessors on a self-contained inline interface."""

  # Inline copy of the former test.idl fixture.
  TEST_IDL = """[
    Exposed=Dao
]
interface Test: Event {
    const double pi = 3.14159;
    void foo(string msg);
    [XAttr] attribute long baz;
    attribute string bar;
    readonly attribute string readonlyAttr;
};
"""

  def setUp(self):
    self.parser = IDLParser(IDLLexer(), mute_error=True)

  def _ParseTest(self):
    filenode = self.parser.ParseText('test.idl', self.TEST_IDL)
    return idl_node_to_ast(filenode)

  def testInterfaceAccessors(self):
    iface = self._ParseTest().definitions[0]
    self.assertEqual('Interface', iface.cls)
    self.assertEqual('Test', iface.name)
    self.assertFalse(iface.partial)
    self.assertFalse(iface.mixin)
    self.assertEqual('Event', iface.inherit.name)
    self.assertEqual(5, len(iface.members))
    self.assertEqual(['Exposed'], [a.name for a in iface.ext_attributes])

  def testConstAccessors(self):
    iface = self._ParseTest().definitions[0]
    const = iface.consts[0]
    self.assertEqual('pi', const.name)
    self.assertEqual('double', const.type.name)
    self.assertEqual('3.14159', const.value)
    self.assertEqual('float', const.value_type)

  def testAttributeAccessors(self):
    iface = self._ParseTest().definitions[0]
    baz, bar, readonly_attr = iface.attributes
    self.assertFalse(baz.readonly)
    self.assertTrue(baz.type.is_primitive)
    self.assertEqual('long', baz.type.name)
    self.assertEqual(['XAttr'], [a.name for a in baz.ext_attributes])
    self.assertTrue(bar.type.is_typeref)
    self.assertEqual('string', bar.type.name)
    self.assertTrue(readonly_attr.readonly)
    self.assertTrue(readonly_attr.type.is_typeref)
    self.assertEqual('string', readonly_attr.type.name)

  def testOperationAccessors(self):
    iface = self._ParseTest().definitions[0]
    op = iface.operations[0]
    self.assertEqual('foo', op.name)
    self.assertTrue(op.return_type.is_primitive)
    self.assertEqual('void', op.return_type.name)
    self.assertEqual(1, len(op.arguments))
    self.assertEqual('msg', op.arguments[0].name)
    self.assertTrue(op.arguments[0].type.is_typeref)

  def testNodeLocationAccessors(self):
    iface = self._ParseTest().definitions[0]
    self.assertTrue(iface.filename.endswith('test.idl'))
    self.assertEqual(4, iface.lineno)


if __name__ == '__main__':
  unittest.main()
