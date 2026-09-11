#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests: Web IDL special operations generate property interceptors.

Web IDL legacy special operations (getter / setter / deleter) map onto V8
named / indexed property interceptors the same way json tool chain "handlers"
entries do (see src/core/test.webidl vs src/core/test.json):

  * the property-key argument type picks the interceptor kind:
    string types (DOMString/...) -> named, integer types -> indexed;
  * the generated V8 callbacks call the implementation class methods
    NamedGetter / IndexedSetter / NamedDeleter / ... (json convention),
    which return absl::StatusOr: an error (e.g. property not found) makes
    the callback return v8::Intercepted::kNo so V8 falls back to ordinary
    property lookup; success is claimed with kYes;
  * InstallInterfaceTemplate installs both handler configurations through
    instance_object_template->SetHandler(...), query/enumerator/definer/
    descriptor slots staying nullptr (they have no Web IDL syntax);
  * special operations are not exposed as regular methods/operations.

Run from src/tools/idl_gen_cpp/:
    python -m unittest gen_cpp_binding_interceptor_test -v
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
from gen_cpp_binding import (  # noqa: E402
    _CollectInterceptors,
    generate_v8_interface_header,
    generate_v8_interface_source,
)

_FULL_DEMO_IDL = """\
[Exposed=Window] interface InterceptorDemo {
  attribute DOMString label;
  void ping();
  getter DOMString (DOMString name);
  getter Event (unsigned long index);
  setter DOMString (DOMString name, Event value);
  setter Event (unsigned long index, Event value);
  deleter boolean (DOMString name);
  deleter boolean (unsigned long index);
};
"""

_NULLABLE_VALUE_IDL = """\
[Exposed=Window] interface NullableValueDemo {
  getter DOMString? (DOMString name);
  setter DOMString (DOMString name, DOMString? value);
  deleter boolean (unsigned long index);
};
"""

_EXCEPTION_IDL = """\
[Exposed=Window] interface ExceptionDemo {
  [CallWith=ScriptState, RaisesException] getter DOMString? (DOMString name);
  [RaisesException] setter DOMString (DOMString name, DOMString? value);
};
"""

_PLAIN_IDL = """\
[Exposed=Window] interface PlainDemo {
  attribute DOMString label;
  void ping();
};
"""

_SKIP_DEMO_IDL = """\
[Exposed=Window] interface SkipDemo {
  getter DOMString (double index);
  getter DOMString (DOMString name);
  getter DOMString (DOMString other);
  setter DOMString (DOMString property);
};
"""


def _ParseOneInterface(idl_text: str):
  """Parse a single .webidl text and return its InterfaceNode (or fail)."""
  tmp_dir = tempfile.mkdtemp(prefix='idl_interceptor_test_')
  idl_file = Path(tmp_dir) / 'interceptor_demo.webidl'
  idl_file.write_text(idl_text, encoding='utf-8')
  idl_files, parsed, interface_names = ParseIDLFiles(tmp_dir)
  assert parsed, 'test .webidl failed to parse'
  ast = parsed[0][1]
  ifaces = [d for d in ast.definitions if d.cls == 'Interface']
  assert len(ifaces) == 1
  return ifaces[0]


class InterceptorCollectionTest(unittest.TestCase):
  """特殊操作 -> (role, kind) 收集与非法特殊操作的跳过。"""

  def test_collects_six_interceptors_in_declaration_order(self):
    iface = _ParseOneInterface(_FULL_DEMO_IDL)
    got = ['%s/%s' % (role, kind)
           for role, kind, op in _CollectInterceptors(iface)]
    self.assertEqual(
        got,
        ['getter/named', 'getter/indexed',
         'setter/named', 'setter/indexed',
         'deleter/named', 'deleter/indexed'])

  def test_no_interceptors_for_plain_interface(self):
    iface = _ParseOneInterface(_PLAIN_IDL)
    self.assertEqual(_CollectInterceptors(iface), [])

  def test_malformed_special_operations_are_skipped_with_warning(self):
    iface = _ParseOneInterface(_SKIP_DEMO_IDL)
    stderr = io.StringIO()
    with contextlib.redirect_stderr(stderr):
      got = _CollectInterceptors(iface)
    # 只有第二个命名 getter 是合法的: double 键 / 单参数 setter / 重复命名
    # getter 都被跳过并提示。
    self.assertEqual(len(got), 1)
    self.assertEqual(got[0][0], 'getter')
    self.assertEqual(got[0][1], 'named')
    self.assertEqual(stderr.getvalue().count('Skipping special operation'), 3)


class InterceptorHeaderTest(unittest.TestCase):
  """v8_{name}.h: V8{Class} 的静态拦截器回调声明。"""

  @classmethod
  def setUpClass(cls):
    cls.iface = _ParseOneInterface(_FULL_DEMO_IDL)
    cls.header = generate_v8_interface_header(cls.iface, 'qtv8')

  def test_declares_all_six_callbacks(self):
    for name in ('NamedPropertyGetterCallback',
                 'IndexedPropertyGetterCallback',
                 'NamedPropertySetterCallback',
                 'IndexedPropertySetterCallback',
                 'NamedPropertyDeleterCallback',
                 'IndexedPropertyDeleterCallback'):
      self.assertIn('static v8::Intercepted %s(' % name, self.header)

  def test_declaration_signatures_match_callback_definitions(self):
    self.assertIn(
        'static v8::Intercepted NamedPropertyGetterCallback(\n'
        '      v8::Local<v8::Name> v8_property_name,\n'
        '      const v8::PropertyCallbackInfo<v8::Value>& info);',
        self.header)
    self.assertIn(
        'static v8::Intercepted IndexedPropertySetterCallback(\n'
        '      uint32_t property,\n'
        '      v8::Local<v8::Value> v8_property_value,\n'
        '      const v8::PropertyCallbackInfo<void>& info);',
        self.header)
    self.assertIn(
        'static v8::Intercepted NamedPropertyDeleterCallback(\n'
        '      v8::Local<v8::Name> v8_property_name,\n'
        '      const v8::PropertyCallbackInfo<v8::Boolean>& info);',
        self.header)

  def test_plain_interface_has_no_handler_declarations(self):
    header = generate_v8_interface_header(
        _ParseOneInterface(_PLAIN_IDL), 'qtv8')
    self.assertNotIn('PropertyGetterCallback', header)
    self.assertNotIn('PropertySetterCallback', header)
    self.assertNotIn('PropertyDeleterCallback', header)


class InterceptorCallbackTest(unittest.TestCase):
  """v8_{name}.cpp: 拦截器回调体(与 json 工具链的 handlers 约定一致)。"""

  @classmethod
  def setUpClass(cls):
    cls.iface = _ParseOneInterface(_FULL_DEMO_IDL)
    cls.source = generate_v8_interface_source(cls.iface, 'qtv8')

  def test_named_getter_string_return_checks_null_state(self):
    self.assertIn(
        'v8::Intercepted V8InterceptorDemo::NamedPropertyGetterCallback(\n'
        '    v8::Local<v8::Name> v8_property_name,\n'
        '    const v8::PropertyCallbackInfo<v8::Value>& info) {',
        self.source)
    self.assertIn(
        'embd::String property{embd::V8GetArgValue<embd::String>(info, '
        'v8_property_name)};', self.source)
    self.assertIn('auto&& result{receiver->NamedGetter(property)};',
                  self.source)
    self.assertIn('if (!result.ok()) { return v8::Intercepted::kNo; }',
                  self.source)
    # DOMString 返回值: Null 态按"无此属性"处理
    self.assertIn('if (result.value().IsNull()) { '
                  'return v8::Intercepted::kNo; }', self.source)
    self.assertIn('embd::V8SetReturnValue(info, result.value());',
                  self.source)
    self.assertIn('return v8::Intercepted::kYes;', self.source)

  def test_indexed_getter_object_return_checks_pointer(self):
    self.assertIn(
        'v8::Intercepted V8InterceptorDemo::IndexedPropertyGetterCallback(\n'
        '    uint32_t property, const v8::PropertyCallbackInfo<v8::Value>& '
        'info) {', self.source)
    self.assertIn('auto&& result{receiver->IndexedGetter(property)};',
                  self.source)
    # Event 是指针返回: 空指针按"无此属性"处理(不判 IsNull)
    self.assertIn('if (!result.value()) { return v8::Intercepted::kNo; }',
                  self.source)
    self.assertNotIn('IsNull()', self.source.split(
        'IndexedPropertyGetterCallback', 1)[1].split(
            'IndexedPropertySetterCallback', 1)[0])

  def test_named_setter_checks_and_converts_value(self):
    self.assertIn(
        'embd::String property{embd::V8GetArgValue<embd::String>(info, '
        'v8_property_name)};', self.source)
    self.assertIn('if (!embd::CheckArg<embd::ArgItem<Event>>(isolate, '
                  'v8_property_value)) { return v8::Intercepted::kYes; }',
                  self.source)
    self.assertIn('auto&& value{embd::V8GetArgValue<Event>(info, '
                  'v8_property_value)};', self.source)
    self.assertIn('auto&& result{receiver->NamedSetter(property, value)};',
                  self.source)
    self.assertIn('if (result.ok()) {', self.source)

  def test_indexed_setter_reuses_uint32_property(self):
    # indexed 回调的 property 是形参: 不再声明 embd::String property
    indexed_part = self.source.split('IndexedPropertySetterCallback', 1)[1]
    self.assertIn('auto&& result{receiver->IndexedSetter(property, value)};',
                  indexed_part)
    self.assertNotIn('embd::String property{', indexed_part.split(
        'return v8::Intercepted::kNo;', 1)[0])

  def test_deleters_report_boolean_result(self):
    self.assertIn('auto&& result{receiver->NamedDeleter(property)};',
                  self.source)
    self.assertIn('auto&& result{receiver->IndexedDeleter(property)};',
                  self.source)
    self.assertIn('embd::V8SetReturnValue(info, result.value());',
                  self.source)
    # 失败路径: 模板兜底 kNo
    self.assertGreaterEqual(
        self.source.count('return v8::Intercepted::kNo;'), 4)

  def test_special_operations_are_not_regular_operations(self):
    # 匿名特殊操作不出现在 OperationConfig(只有 ping 一个操作)
    self.assertIn('{"ping", 0, InterceptorDemoPingOperationCallback,',
                  self.source)
    self.assertNotIn('NamedGetterOperationCallback', self.source)
    self.assertNotIn('NamedSetterOperationCallback', self.source)
    self.assertNotIn('PropertyGetterAttributeGetterCallback', self.source)
    # label 属性只安装一次(定义 + 安装配置 + 引用表之外不再出现)
    self.assertEqual(self.source.count(
        '"label", InterceptorDemoLabelAttributeGetterCallback,'), 1)
    # 六个拦截器回调各定义一次
    for name in ('NamedPropertyGetterCallback',
                 'IndexedPropertyGetterCallback',
                 'NamedPropertySetterCallback',
                 'IndexedPropertySetterCallback',
                 'NamedPropertyDeleterCallback',
                 'IndexedPropertyDeleterCallback'):
      self.assertEqual(
          self.source.count('v8::Intercepted V8InterceptorDemo::%s(' % name),
          1)

  def test_nullable_setter_value_uses_nullable_arg_item(self):
    source = generate_v8_interface_source(
        _ParseOneInterface(_NULLABLE_VALUE_IDL), 'qtv8')
    self.assertIn('if (!embd::CheckArg<embd::NullableArgItem<embd::String>>'
                  '(isolate, v8_property_value)) { '
                  'return v8::Intercepted::kYes; }', source)
    # 值转换类型与检查类型分开: V8GetArgValue 仍取 embd::String
    self.assertIn('auto&& value{embd::V8GetArgValue<embd::String>(info, '
                  'v8_property_value)};', source)

  def test_callwith_and_raiseexception_are_injected(self):
    source = generate_v8_interface_source(
        _ParseOneInterface(_EXCEPTION_IDL), 'qtv8')
    # getter: ScriptState + ExceptionState 前缀参数
    self.assertIn('embd::ScriptState* script_state{embd::ScriptState::From('
                  'isolate, current_context)};', source)
    self.assertIn('auto&& result{receiver->NamedGetter(script_state, '
                  'exception_state, property)};', source)
    self.assertIn('if (exception_state.HadException()) { '
                  'return v8::Intercepted::kYes; }', source)
    # setter: 只有 ExceptionState
    self.assertIn('auto&& result{receiver->NamedSetter(exception_state, '
                  'property, value)};', source)

  def test_plain_interface_has_no_interceptor_code(self):
    source = generate_v8_interface_source(
        _ParseOneInterface(_PLAIN_IDL), 'qtv8')
    self.assertNotIn('NamedGetter', source)
    self.assertNotIn('PropertyGetterCallback', source)
    self.assertNotIn('SetHandler', source)
    self.assertNotIn('Intercepted', source)


class InterceptorInstallTest(unittest.TestCase):
  """InstallInterfaceTemplate: SetHandler 配置 + 引用表。"""

  @classmethod
  def setUpClass(cls):
    cls.iface = _ParseOneInterface(_FULL_DEMO_IDL)
    cls.source = generate_v8_interface_source(cls.iface, 'qtv8')

  def test_installs_named_and_indexed_handlers(self):
    self.assertEqual(self.source.count(
        'instance_object_template->SetHandler('), 2)
    self.assertIn('v8::NamedPropertyHandlerConfiguration(', self.source)
    self.assertIn('v8::IndexedPropertyHandlerConfiguration(', self.source)

  def test_handler_slots_follow_v8_order_with_nullptr_gaps(self):
    # 槽位顺序: getter, setter, query, deleter, enumerator, definer,
    # descriptor —— query/enumerator/definer/descriptor 无 Web IDL 语法。
    named_block = self.source.split(
        'v8::NamedPropertyHandlerConfiguration(', 1)[1].split('));', 1)[0]
    self.assertIn('qtv8::V8InterceptorDemo::NamedPropertyGetterCallback,',
                  named_block)
    self.assertIn('qtv8::V8InterceptorDemo::NamedPropertySetterCallback,',
                  named_block)
    self.assertIn('qtv8::V8InterceptorDemo::NamedPropertyDeleterCallback,',
                  named_block)
    self.assertEqual(named_block.count('nullptr,'), 4)
    indexed_block = self.source.split(
        'v8::IndexedPropertyHandlerConfiguration(', 1)[1].split('));', 1)[0]
    self.assertIn('qtv8::V8InterceptorDemo::IndexedPropertyGetterCallback,',
                  indexed_block)
    self.assertIn('qtv8::V8InterceptorDemo::IndexedPropertySetterCallback,',
                  indexed_block)
    self.assertIn('qtv8::V8InterceptorDemo::IndexedPropertyDeleterCallback,',
                  indexed_block)

  def test_ref_table_keeps_all_interceptor_callbacks(self):
    ref_table = self.source.split('GetRefTableOfV8InterceptorDemo()', 1)[1]
    for name in ('NamedPropertyGetterCallback',
                 'IndexedPropertyGetterCallback',
                 'NamedPropertySetterCallback',
                 'IndexedPropertySetterCallback',
                 'NamedPropertyDeleterCallback',
                 'IndexedPropertyDeleterCallback'):
      self.assertIn('reinterpret_cast<intptr_t>(V8InterceptorDemo::%s)' % name,
                    ref_table)


if __name__ == '__main__':
  unittest.main(verbosity=2)
