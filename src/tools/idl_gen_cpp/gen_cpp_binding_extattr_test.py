#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests: [NotEnumerable] / [LegacyUnforgeable] extended attributes.

Member-level extended attributes shape how attributes / operations are
installed in InstallInterfaceTemplate (embd::AttributeConfig /
OperationConfig):

  * [NotEnumerable]        -> v8::DontEnum: the property is not enumerated
                              by for-in / Object.keys;
  * [LegacyUnforgeable]    -> v8::DontDelete + embd::Dependence::kInstance:
                              the member becomes an own, non-configurable
                              property of every instance (not the prototype),
                              per the Web IDL [Unforgeable] rules;
  * both can be combined;  [LegacyUnforgeable] is ignored (with a warning)
    on static / overloaded operations and on static attributes.

Run from src/tools/idl_gen_cpp/:
    python -m unittest gen_cpp_binding_extattr_test -v
"""

from __future__ import annotations

import contextlib
import io
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from utils import ParseIDLFiles  # noqa: E402
from gen_cpp_binding import generate_v8_interface_source  # noqa: E402

_EXTATTR_DEMO_IDL = """\
[Exposed=Window] interface ExtAttrDemo {
  attribute DOMString plain;
  [NotEnumerable] attribute DOMString hidden;
  [LegacyUnforgeable] readonly attribute DOMString fixed;
  [LegacyUnforgeable, NotEnumerable] attribute unsigned long locked;
  void ping();
  [NotEnumerable] void quiet();
  [LegacyUnforgeable] void freeze();
  [NotEnumerable] static void sQuiet();
  [LegacyUnforgeable] void overloadedRun();
  [LegacyUnforgeable] void overloadedRun(unsigned long x);
  [LegacyUnforgeable] static void badStatic();
};
"""

_PLAIN_IDL = """\
[Exposed=Window] interface PlainDemo {
  attribute DOMString label;
  void ping();
};
"""


def _ParseOneInterface(idl_text: str):
  """Parse a single .webidl text and return its InterfaceNode (or fail)."""
  tmp_dir = tempfile.mkdtemp(prefix='idl_extattr_test_')
  idl_file = Path(tmp_dir) / 'ext_attr_demo.webidl'
  idl_file.write_text(idl_text, encoding='utf-8')
  idl_files, parsed, interface_names = ParseIDLFiles(tmp_dir)
  assert parsed, 'test .webidl failed to parse'
  ast = parsed[0][1]
  ifaces = [d for d in ast.definitions if d.cls == 'Interface']
  assert len(ifaces) == 1
  return ifaces[0]


class NotEnumerableTest(unittest.TestCase):
  """[NotEnumerable]: 属性/操作安装 v8::DontEnum(默认位置不变)。"""

  @classmethod
  def setUpClass(cls):
    cls.source = generate_v8_interface_source(
        _ParseOneInterface(_EXTATTR_DEMO_IDL), 'qtv8')

  def test_attribute_gets_dont_enum_on_prototype(self):
    # setter 保留(writable 属性仍可赋值), 只是不可枚举。
    self.assertIn(
        '{"hidden", ExtAttrDemoHiddenAttributeGetterCallback, '
        'ExtAttrDemoHiddenAttributeSetterCallback,\n'
        '  static_cast<v8::PropertyAttribute>(v8::DontEnum), '
        'embd::Dependence::kPrototype},', self.source)

  def test_operation_gets_dont_enum_on_prototype(self):
    self.assertIn(
        '{"quiet", 0, ExtAttrDemoQuietOperationCallback,\n'
        '  static_cast<v8::PropertyAttribute>(v8::DontEnum), '
        'embd::Dependence::kPrototype},', self.source)

  def test_static_operation_gets_dont_enum_on_construct(self):
    self.assertIn(
        '{"sQuiet", 0, ExtAttrDemoStaticSQuietOperationCallback,\n'
        '  static_cast<v8::PropertyAttribute>(v8::DontEnum), '
        'embd::Dependence::kConstruct},', self.source)

  def test_plain_members_keep_defaults(self):
    self.assertIn(
        '{"plain", ExtAttrDemoPlainAttributeGetterCallback, '
        'ExtAttrDemoPlainAttributeSetterCallback,\n'
        '  v8::PropertyAttribute::None, embd::Dependence::kPrototype},',
        self.source)
    self.assertIn(
        '{"ping", 0, ExtAttrDemoPingOperationCallback,\n'
        '  v8::PropertyAttribute::None, embd::Dependence::kPrototype},',
        self.source)


class LegacyUnforgeableTest(unittest.TestCase):
  """[LegacyUnforgeable]: 成员成为实例的自有属性(kInstance + DontDelete)。"""

  @classmethod
  def setUpClass(cls):
    cls.source = generate_v8_interface_source(
        _ParseOneInterface(_EXTATTR_DEMO_IDL), 'qtv8')

  def test_readonly_attribute_installed_on_instance(self):
    # readonly: 无 setter; 只安装于实例模板(不重复上原型), 不可删除。
    self.assertIn(
        '{"fixed", ExtAttrDemoFixedAttributeGetterCallback, nullptr,\n'
        '  static_cast<v8::PropertyAttribute>(v8::DontDelete), '
        'embd::Dependence::kInstance},', self.source)
    self.assertEqual(self.source.count(
        '"fixed", ExtAttrDemoFixedAttributeGetterCallback, nullptr,'), 1)

  def test_writable_attribute_keeps_setter(self):
    self.assertIn(
        '{"locked", ExtAttrDemoLockedAttributeGetterCallback, '
        'ExtAttrDemoLockedAttributeSetterCallback,\n'
        '  static_cast<v8::PropertyAttribute>(v8::DontEnum | '
        'v8::DontDelete), embd::Dependence::kInstance},', self.source)

  def test_operation_installed_on_instance(self):
    self.assertIn(
        '{"freeze", 0, ExtAttrDemoFreezeOperationCallback,\n'
        '  static_cast<v8::PropertyAttribute>(v8::DontDelete), '
        'embd::Dependence::kInstance},', self.source)

  def test_static_and_overloaded_unforgeable_are_ignored_with_warning(self):
    source = generate_v8_interface_source(
        _ParseOneInterface(_EXTATTR_DEMO_IDL), 'qtv8')
    stderr = io.StringIO()
    with contextlib.redirect_stderr(stderr):
      generate_v8_interface_source(
          _ParseOneInterface(_EXTATTR_DEMO_IDL), 'qtv8')
    # 重载组(overloadedRun)与 static 操作(badStatic)不受 [LegacyUnforgeable]
    # 影响: 留在默认位置、无 DontDelete, 并且各自打印一条跳过提示。
    self.assertIn(
        '{"overloadedRun", 0, ExtAttrDemoOverloadedRunOperationCallback,\n'
        '  v8::PropertyAttribute::None, embd::Dependence::kPrototype},',
        source)
    self.assertIn(
        '{"badStatic", 0, ExtAttrDemoStaticBadStaticOperationCallback,\n'
        '  v8::PropertyAttribute::None, embd::Dependence::kConstruct},',
        source)
    self.assertEqual(
        stderr.getvalue().count('Skipping [LegacyUnforgeable]'), 2)

  def test_callbacks_and_ref_table_are_not_affected(self):
    # 拦截属性不改变回调本身: getter/setter 回调与引用表照常生成。
    self.assertIn('void ExtAttrDemoHiddenAttributeGetterCallback(',
                  self.source)
    self.assertIn('void ExtAttrDemoHiddenAttributeSetterCallback(',
                  self.source)
    self.assertIn(
        'reinterpret_cast<intptr_t>(ExtAttrDemoFreezeOperationCallback)',
        self.source)


class PlainInterfaceRegressionTest(unittest.TestCase):
  """没有这些扩展属性时, 生成的安装配置与之前完全一致。"""

  def test_no_attribute_related_text(self):
    source = generate_v8_interface_source(
        _ParseOneInterface(_PLAIN_IDL), 'qtv8')
    self.assertNotIn('DontEnum', source)
    self.assertNotIn('DontDelete', source)
    self.assertNotIn('kInstance', source)
    self.assertIn('v8::PropertyAttribute::None, embd::Dependence::kPrototype',
                  source)


if __name__ == '__main__':
  unittest.main(verbosity=2)
