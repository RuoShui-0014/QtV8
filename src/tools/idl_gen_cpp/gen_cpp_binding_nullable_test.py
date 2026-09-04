#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests: Web IDL nullable ('?') types drive the generated V8 bridge.

The generated callbacks must honor the '?' marker the same way the json
tool chain does (see json_gen_cpp/type_map_test.py):

  * nullable string arguments / attribute values  (DOMString? / ByteString? /
    USVString?) accept JS null/undefined -> checked with embd::NullableArgItem,
    converted into the Null state of embd::String;
  * nullable object/interface arguments (Foo?) also accept null -> nullptr;
  * nullable string return values are set with embd::V8ReturnValue::kNullable
    so the Null state lands as JS null (v8_get_set_value.h);
  * numeric etc. types have no C++ null representation: '?' leaves their
    checks untouched (JS null still raises a TypeError).

Run from src/tools/idl_gen_cpp/:
    python -m unittest gen_cpp_binding_nullable_test -v
"""

from __future__ import annotations

import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from utils import ParseIDLFiles  # noqa: E402
from gen_cpp_binding import (  # noqa: E402
    _NullableCppSupport,
    _NullableReturnString,
    generate_v8_interface_source,
)

_NULLABLE_DEMO_IDL = """\
[Exposed=Window] interface NullableDemo {
  constructor(DOMString? first, Foo? second, optional DOMString? third);
  readonly attribute DOMString? label;
  attribute Foo? maybeFoo;
  attribute DOMString plain;
  DOMString? pick(Foo? a, optional DOMString? b);
  DOMString echo();
  boolean count(optional unsigned long? n);
};
"""


def _ParseOneInterface(idl_text: str):
  """Parse a single .webidl text and return its InterfaceNode (or fail)."""
  tmp_dir = tempfile.mkdtemp(prefix='idl_nullable_test_')
  idl_file = Path(tmp_dir) / 'nullable_demo.webidl'
  idl_file.write_text(idl_text, encoding='utf-8')
  idl_files, parsed, interface_names = ParseIDLFiles(tmp_dir)
  assert parsed, 'test .webidl failed to parse'
  ast = parsed[0][1]
  ifaces = [d for d in ast.definitions if d.cls == 'Interface']
  assert len(ifaces) == 1
  return idl_file, ifaces[0]


class NullablePredicateTest(unittest.TestCase):
  """边界判定: 哪些 '?' 类型在 C++ 侧可表达 null。"""

  def _TypeNodeOf(self, text):
    idl_file, iface = _ParseOneInterface(text)
    return iface.attributes[0].type

  def test_string_and_object_nullable(self):
    t = self._TypeNodeOf(
        '[Exposed=Window] interface X { readonly attribute DOMString? a; };')
    self.assertTrue(t.nullable)
    self.assertTrue(t.is_string_type)
    self.assertTrue(_NullableCppSupport(t))
    self.assertTrue(_NullableReturnString(t))

    t2 = self._TypeNodeOf(
        '[Exposed=Window] interface X { readonly attribute Foo? a; };')
    self.assertTrue(t2.nullable)
    self.assertTrue(t2.is_typeref)
    self.assertTrue(_NullableCppSupport(t2))
    self.assertFalse(_NullableReturnString(t2))  # 对象指针无需 kNullable

  def test_primitive_nullable_not_representable(self):
    t = self._TypeNodeOf(
        '[Exposed=Window] interface X { readonly attribute unsigned long? a; };')
    self.assertTrue(t.nullable)
    self.assertTrue(t.is_primitive)
    self.assertFalse(_NullableCppSupport(t))
    self.assertFalse(_NullableReturnString(t))

  def test_non_nullable(self):
    t = self._TypeNodeOf(
        '[Exposed=Window] interface X { readonly attribute DOMString a; };')
    self.assertFalse(t.nullable)
    self.assertFalse(_NullableCppSupport(t))


class NullableEmissionTest(unittest.TestCase):
  """生成代码逐点断言(与 json 工具链行为一致)。"""

  @classmethod
  def setUpClass(cls):
    _, iface = _ParseOneInterface(_NULLABLE_DEMO_IDL)
    cls.iface = iface
    cls.source = generate_v8_interface_source(iface, 'qtv8')

  def test_nullable_argument_checks(self):
    # 构造器: 必选 DOMString? + Foo? 放行 JS null/undefined
    self.assertIn('embd::CheckRequireArgs<embd::NullableArgItem<embd::String>, '
                  'embd::NullableArgItem<Foo>>(info)', self.source)
    # 构造器可选 DOMString? 参数
    self.assertIn('embd::CheckOptionArg<2, '
                  'embd::NullableArgItem<embd::String>>(info)', self.source)
    # 属性 setter 值: Foo? -> NullableArgItem<Foo>; 转换类型仍为 Foo
    self.assertIn('embd::CheckRequireArgs<embd::NullableArgItem<Foo>>(info)',
                  self.source)
    self.assertIn('embd::V8GetArgValue<Foo>(info, info[0])', self.source)
    # 方法: 必选 Foo? / 可选 DOMString?
    self.assertIn('embd::CheckOptionArg<1, '
                  'embd::NullableArgItem<embd::String>>(info)', self.source)
    # 非可空属性值: 仍为严格 ArgItem
    self.assertIn('embd::CheckRequireArgs<embd::ArgItem<embd::String>>(info)',
                  self.source)

  def test_nullable_return_settings(self):
    # 规格: 类型无 '?' 时正常返回; 'DOMString?' 可能为空, 以 kNullable 设置:
    #   DOMString  -> embd::V8SetReturnValue(info, result/return_value);
    #   DOMString? -> embd::V8SetReturnValue(info, result/return_value,
    #                                        embd::V8ReturnValue::kNullable);
    self.assertIn('embd::V8SetReturnValue(info, return_value, '
                  'embd::V8ReturnValue::kNullable);', self.source)  # label
    self.assertIn('embd::V8SetReturnValue(info, return_value);',
                  self.source)  # plain / maybeFoo(Foo? 指针)
    self.assertIn('embd::V8SetReturnValue(info, result, '
                  'embd::V8ReturnValue::kNullable);', self.source)  # pick
    self.assertIn('embd::V8SetReturnValue(info, result);',
                  self.source)  # echo / count
    # label getter 1 处 + pick 返回 2 处(必选/可选两条路径)
    self.assertEqual(self.source.count('embd::V8ReturnValue::kNullable'), 3)

  def test_primitive_nullable_stays_strict(self):
    # 数值没有 null 表示: unsigned long? 参数仍用严格 ArgItem<uint32_t>
    self.assertIn('embd::CheckOptionArg<0, embd::ArgItem<uint32_t>>(info)',
                  self.source)
    self.assertNotIn('NullableArgItem<uint32_t>', self.source)

  def test_ellipsis_and_unrelated_lines_untouched(self):
    # 无 '?' 泄漏、无模板噪音
    self.assertNotIn('?', self.source)
    self.assertIn('embd::V8GetArgValue<embd::String>(info, info[0])',
                  self.source)


if __name__ == '__main__':
  unittest.main(verbosity=2)
