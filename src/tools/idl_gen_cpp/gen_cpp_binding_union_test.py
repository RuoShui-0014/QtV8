#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests: union typedefs generate IDL union binding classes.

A Web IDL union typedef such as

    typedef (Request or USVString) HeadersInit;

generates one union class per distinct union type in the output directory,
mirroring the dictionary generation (two files per definition):

    v8_union_request_usvstring.h   -- V8UnionRequestOrUSVString + typedef alias
    v8_union_request_usvstring.cpp -- Create / Check / ToV8 / Trace / Clear

Covered here:
  * 命名: 类名 V8Union{A}Or{B}(可空时 ...OrNull)、文件名
    v8_union_{a}_{b}(成员名小写, 用 _ 连接)、成员访问器名;
  * 成员种类: 接口 / 字典 / 另一个 union / 字符串 / 数值 / 布尔 / any /
    object / undefined / sequence / FrozenArray / null(可空);
  * Web IDL 联合类型转换算法(https://webidl.spec.whatwg.org/#es-union)的
    派发顺序(接口 -> 数组 -> 对象 -> 布尔 -> 数值 -> 字符串兜底)、Create 的
    异常分支、Check 的谓词链;
  * 结构相同的 union 共用一个类/文件, 全部 typedef 别名写进同一个头文件;
  * 与其余生成器的衔接: 接口里使用 union typedef 的参数/返回值检查与转换、
    字典里的 union 字段、interface_name_map.json 的 v8_union 条目(xmake 据此
    把生成的 .cpp 加入编译)。

Run from src/tools/idl_gen_cpp/:
    python -m unittest gen_cpp_binding_union_test -v
"""

from __future__ import annotations

import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import gen_cpp_binding as gen  # noqa: E402
from gen_cpp_binding import (  # noqa: E402
    BuildUnionDef,
    CollectUnionTypes,
    GenerateV8UnionFiles,
    UnionAliasNames,
    UnionClassName,
    UnionFileBase,
    UnionTypedefAliases,
    generate_dictionary_header,
    generate_dictionary_source,
    generate_union_header,
    generate_union_source,
    generate_v8_interface_source,
    main,
)
from utils import ParseIDLFiles  # noqa: E402

# 已知类型映射(interface_name_map.json 的一部分): union 成员按它区分
# 接口 / 字典 / 另一个 union; Node 继承 EventTarget 用于"更派生者优先"。
# 末尾三条是匿名 union 的映射项(build_name_map 以联合类型类名为键登记),
# 依赖头(接口/字典引用 union)与 xmake 加入编译都靠它们。
_NAME_MAP = {
    'Request': {'type': 'v8_interface', 'file_name': 'request',
                'class_name': 'Request', 'iface_name': 'Request'},
    'Event': {'type': 'v8_interface', 'file_name': 'event',
              'class_name': 'Event', 'iface_name': 'Event'},
    'EventTarget': {'type': 'v8_interface', 'file_name': 'event_target',
                    'class_name': 'EventTarget', 'iface_name': 'EventTarget',
                    'parent': None},
    'Node': {'type': 'v8_interface', 'file_name': 'node',
             'class_name': 'Node', 'iface_name': 'Node',
             'parent': 'EventTarget'},
    'ParamsOptional': {'type': 'v8_dictionary',
                       'file_name': 'v8_params_optional',
                       'class_name': 'V8ParamsOptional',
                       'iface_name': 'ParamsOptional'},
    'ResultOptional': {'type': 'v8_dictionary',
                       'file_name': 'v8_result_optional',
                       'class_name': 'V8ResultOptional',
                       'iface_name': 'ResultOptional'},
    'V8UnionRequestOrResultOptional': {
        'type': 'v8_union', 'file_name': 'v8_union_request_resultoptional',
        'class_name': 'V8UnionRequestOrResultOptional',
        'iface_name': 'V8UnionRequestOrResultOptional', 'anonymous': True},
    'V8UnionRequestOrEvent': {
        'type': 'v8_union', 'file_name': 'v8_union_request_event',
        'class_name': 'V8UnionRequestOrEvent',
        'iface_name': 'V8UnionRequestOrEvent', 'anonymous': True},
    'V8UnionRequestOrEventOrNull': {
        'type': 'v8_union', 'file_name': 'v8_union_request_event_null',
        'class_name': 'V8UnionRequestOrEventOrNull',
        'iface_name': 'V8UnionRequestOrEventOrNull', 'anonymous': True},
}

_UNION_DEMO_IDL = """\
typedef (Request or USVString) HeadersInit;
"""

_END_TO_END_IDL = """\
[Exposed=Window] interface Request {
  readonly attribute DOMString url;
};

dictionary ParamsOptional {
  unsigned long value = 0;
};

typedef (Request or USVString) HeadersInit;
// 同一个 union 类型: 共用 V8UnionRequestOrUSVString / v8_union_request_usvstring
typedef (Request or USVString) HeadersSource;
typedef (Request or ParamsOptional) RequestInitValue;
// 非 union typedef: 仍由其它生成器处理, 不产生 v8_union_*.h/.cpp
typedef DOMString PlainString;
"""

_UNION_USER_IDL = """\
[Exposed=Window] interface UnionUser {
  [CallWith=ScriptState] void applyHeaders(HeadersInit headers);
  attribute HeadersInit? maybeHeaders;
  HeadersInit getHeaders();
};
"""

_DICT_UNION_IDL = """\
dictionary HeaderHolder {
  HeadersInit headers;
  ParamsOptional params_optional;
};
"""

# 匿名 union(直接写在成员类型上, 没有 typedef 名字)。
_INLINE_UNION_IDL = """\
[Exposed=Window] interface InlineUnionUser {
  attribute (Request or ResultOptional) option;
  [CallWith=ScriptState] void testUnion((Request or ResultOptional) option);
  (Request or ResultOptional) getOption();
  void many(sequence<(Request or Event)> values);
  void maybe((Request or Event)? value);
};
"""

_INLINE_UNION_DICT_IDL = """\
dictionary InlineUnionBag {
  (Request or ResultOptional) option;
  DOMString label;
};
"""


def _ParseDefinitions(idl_text: str, filename: str = 'union_demo.webidl'):
  """解析一段 .webidl 文本, 返回(定义列表, 文件路径)。"""
  tmp_dir = tempfile.mkdtemp(prefix='idl_union_test_')
  idl_file = Path(tmp_dir) / filename
  idl_file.write_text(idl_text, encoding='utf-8')
  _, parsed, _ = ParseIDLFiles(tmp_dir)
  assert parsed, 'test .webidl failed to parse'
  return parsed[0][1].definitions, idl_file


def _FindDefinition(definitions, name: str):
  for defn in definitions:
    if getattr(defn, 'name', None) == name:
      return defn
  raise AssertionError('definition %s not found' % name)


def _UnionDefOf(idl_text: str, typedef_name: str):
  definitions, _ = _ParseDefinitions(idl_text)
  union_def = BuildUnionDef(_FindDefinition(definitions, typedef_name))
  assert union_def is not None, '%s is not a union typedef' % typedef_name
  return union_def


def _FirstInlineUnionType(idl_text: str):
  """取第一处匿名 union 的 TypeNode(属性 / 操作参数 / 返回值)。"""
  definitions, _ = _ParseDefinitions(idl_text)
  for defn in definitions:
    for attr in getattr(defn, 'attributes', ()) or ():
      if attr.type is not None and attr.type.is_union:
        return attr.type
    for op in getattr(defn, 'operations', ()) or ():
      for arg in op.arguments:
        if arg.type is not None and arg.type.is_union:
          return arg.type
      if op.return_type is not None and op.return_type.is_union:
        return op.return_type
  raise AssertionError('no inline union type found')


class UnionTestCase(unittest.TestCase):
  """共用夹具: 设置 g_name_map(成员种类判定依赖它)。"""

  def setUp(self):
    self._saved_name_map = gen.g_name_map
    gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}

  def tearDown(self):
    gen.g_name_map = self._saved_name_map


class UnionNamingTest(UnionTestCase):
  """类名 / 文件名 / 成员名(与 Chromium 的 v8_union_* 命名一致)。"""

  def test_interface_or_string_union(self):
    union_def = _UnionDefOf(_UNION_DEMO_IDL, 'HeadersInit')
    self.assertEqual(union_def.class_name, 'V8UnionRequestOrUSVString')
    self.assertEqual(union_def.file_base, 'v8_union_request_usvstring')
    self.assertEqual(union_def.idl_name, '(Request or USVString)')
    self.assertEqual([member.name for member in union_def.members],
                     ['Request', 'USVString'])
    self.assertEqual([member.content_type for member in union_def.members],
                     ['kRequest', 'kUSVString'])
    self.assertEqual([member.var for member in union_def.members],
                     ['member_request_', 'member_usv_string_'])

  def test_primitive_member_names(self):
    union_def = _UnionDefOf('typedef (boolean or unsigned long long) Prims;\n',
                            'Prims')
    self.assertEqual(union_def.class_name,
                     'V8UnionBooleanOrUnsignedLongLong')
    self.assertEqual(union_def.file_base,
                     'v8_union_boolean_unsignedlonglong')
    self.assertEqual([member.name for member in union_def.members],
                     ['Boolean', 'UnsignedLongLong'])
    self.assertEqual([member.cpp_type for member in union_def.members],
                     ['bool', 'uint64_t'])

  def test_nested_unions_are_flattened(self):
    first = _UnionDefOf(
        'typedef ((Request or USVString) or Event) Nested;\n', 'Nested')
    second = _UnionDefOf(
        'typedef (Request or (USVString or Event)) Nested;\n', 'Nested')
    for union_def in (first, second):
      self.assertEqual(union_def.class_name,
                       'V8UnionRequestOrUSVStringOrEvent')
      self.assertEqual(union_def.file_base,
                       'v8_union_request_usvstring_event')
      self.assertEqual(union_def.idl_name, '(Request or USVString or Event)')

  def test_duplicate_members_are_deduplicated(self):
    union_def = _UnionDefOf(
        'typedef (Request or (Request or Event)) Duplicated;\n', 'Duplicated')
    self.assertEqual([member.name for member in union_def.members],
                     ['Request', 'Event'])

  def test_nullable_union_appends_or_null(self):
    union_def = _UnionDefOf(
        'typedef (Request or USVString)? MaybeHeaders;\n', 'MaybeHeaders')
    self.assertTrue(union_def.includes_null)
    self.assertEqual(union_def.class_name,
                     'V8UnionRequestOrUSVStringOrNull')
    self.assertEqual(union_def.file_base, 'v8_union_request_usvstring_null')
    self.assertEqual(union_def.idl_name, '(Request or USVString)?')
    self.assertTrue(union_def.members[-1].is_null)

  def test_nullable_member_makes_union_nullable(self):
    union_def = _UnionDefOf('typedef (Request? or long) NullableMember;\n',
                            'NullableMember')
    self.assertTrue(union_def.includes_null)
    self.assertEqual(union_def.class_name, 'V8UnionRequestOrLongOrNull')

  def test_sequence_and_frozen_array_member_names(self):
    sequence = _UnionDefOf(
        'typedef (Request or sequence<DOMString>) Seq;\n', 'Seq')
    self.assertEqual(sequence.class_name,
                     'V8UnionRequestOrDOMStringSequence')
    frozen = _UnionDefOf(
        'typedef (Request or FrozenArray<Event>) Frozen;\n', 'Frozen')
    self.assertEqual(frozen.class_name, 'V8UnionRequestOrEventFrozenArray')

  def test_non_union_typedef_has_no_union_def(self):
    definitions, _ = _ParseDefinitions('typedef DOMString MyString;\n')
    self.assertIsNone(BuildUnionDef(_FindDefinition(definitions, 'MyString')))

  def test_interface_members_are_dispatched_most_derived_first(self):
    union_def = _UnionDefOf('typedef (EventTarget or Node) NodeLike;\n',
                            'NodeLike')
    # 声明顺序保持(ContentType / 访问器), 派发顺序更派生者优先。
    self.assertEqual([member.name for member in union_def.members],
                     ['EventTarget', 'Node'])
    self.assertEqual([member.name for member in union_def.DispatchMembers()],
                     ['Node', 'EventTarget'])


class UnionHeaderTest(UnionTestCase):
  """v8_union_request_usvstring.h: 类定义 / 成员访问器 / typedef 别名。"""

  @classmethod
  def setUpClass(cls):
    cls._saved_name_map = gen.g_name_map
    gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}
    cls.union_def = _UnionDefOf(_UNION_DEMO_IDL, 'HeadersInit')
    cls.header = generate_union_header(cls.union_def, 'dweb')

  @classmethod
  def tearDownClass(cls):
    gen.g_name_map = cls._saved_name_map

  def test_class_definition(self):
    self.assertIn('class BASE_EXPORT V8UnionRequestOrUSVString final '
                  ': public embd::UnionBase {', self.header)

  def test_content_type_enum_keeps_declaration_order(self):
    self.assertIn('enum class ContentType { kRequest, kUSVString };',
                  self.header)

  def test_union_name_in_idl(self):
    self.assertIn('static constexpr const char* UnionNameInIDL() {',
                  self.header)
    self.assertIn('return "(Request or USVString)";', self.header)

  def test_factory_and_check_declarations(self):
    self.assertIn('static V8UnionRequestOrUSVString* Create(', self.header)
    self.assertIn('embd::ExceptionState& exception_state);', self.header)
    self.assertIn('v8::Local<v8::Value> v8_value);', self.header)
    self.assertIn('static bool Check(v8::Isolate* isolate, '
                  'v8::Local<v8::Value> v8_value);', self.header)

  def test_typedef_alias_is_emitted(self):
    self.assertIn('using HeadersInit = V8UnionRequestOrUSVString;',
                  self.header)

  def test_member_declarations(self):
    # 接口成员: 前置声明 + cppgc::Member 存储(不 include 接口头)。
    self.assertIn('class Request;', self.header)
    self.assertIn('cppgc::Member<Request> member_request_;', self.header)
    self.assertIn('#include "embedder/emb_string.h"', self.header)
    self.assertNotIn('class USVString;', self.header)
    self.assertIn('embd::String member_usv_string_;', self.header)

  def test_member_constructors(self):
    self.assertIn('explicit V8UnionRequestOrUSVString(Request* value)\n'
                  '      : content_type_(ContentType::kRequest), '
                  'member_request_(value) {', self.header)
    self.assertIn('explicit V8UnionRequestOrUSVString(const embd::String& '
                  'value);', self.header)
    self.assertIn('explicit V8UnionRequestOrUSVString(embd::String&& value);',
                  self.header)

  def test_member_accessors(self):
    self.assertIn('bool IsRequest() const { return content_type_ == '
                  'ContentType::kRequest; }', self.header)
    self.assertIn('Request* GetAsRequest() const {', self.header)
    self.assertIn('return member_request_.Get();', self.header)
    self.assertIn('void Set(Request* value) {', self.header)
    self.assertIn('bool IsUSVString() const { return content_type_ == '
                  'ContentType::kUSVString; }', self.header)
    self.assertIn('const embd::String& GetAsUSVString() const {', self.header)
    self.assertIn('return member_usv_string_;', self.header)
    self.assertIn('void Set(const embd::String& value);', self.header)
    self.assertIn('ContentType GetContentType() const { return content_type_; }',
                  self.header)

  def test_to_v8_and_trace_declarations(self):
    self.assertIn('v8::Local<v8::Value> ToV8(embd::ScriptState* '
                  'script_state) const;', self.header)
    self.assertIn('void Trace(cppgc::Visitor* visitor) const override;',
                  self.header)


class UnionSourceTest(UnionTestCase):
  """v8_union_request_usvstring.cpp: 转换算法 / 转换实现 / 回收。"""

  @classmethod
  def setUpClass(cls):
    cls._saved_name_map = gen.g_name_map
    gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}
    cls.union_def = _UnionDefOf(_UNION_DEMO_IDL, 'HeadersInit')
    cls.source = generate_union_source(cls.union_def, 'dweb')

  @classmethod
  def tearDownClass(cls):
    gen.g_name_map = cls._saved_name_map

  def test_includes(self):
    self.assertIn('#include "v8_union_request_usvstring.h"', self.source)
    self.assertIn('#include "request.h"', self.source)
    self.assertIn('#include "v8_request.h"', self.source)
    self.assertIn('#include "embedder/exception_state.h"', self.source)
    self.assertIn('#include "embedder/v8_get_set_value.h"', self.source)

  def test_create_checks_interface_before_string(self):
    interface_pos = self.source.index('V8Request::HasInstance(isolate, '
                                      'v8_value)')
    string_pos = self.source.index('embd::V8GetArgValue<embd::String>(')
    self.assertLess(interface_pos, string_pos)

  def test_create_converts_interface_member(self):
    self.assertIn('auto&& blink_value{V8Request::ToWrappableUnsafe(\n'
                  '            isolate, v8_value.As<v8::Object>())};',
                  self.source)
    self.assertIn('return embd::MakeThreadCppgcObject<'
                  'V8UnionRequestOrUSVString>(blink_value);', self.source)

  def test_create_converts_string_member_unconditionally(self):
    # 字符串成员是兜底分支(任何值都可 ToString): 不生成 if 条件, 移动后构造。
    self.assertIn('    auto&& blink_value{embd::V8GetArgValue<embd::String>(\n'
                  '            isolate, v8_value)};', self.source)
    self.assertIn('return embd::MakeThreadCppgcObject<'
                  'V8UnionRequestOrUSVString>(std::move(blink_value));',
                  self.source)
    # 兜底分支之后的 return nullptr 不可达, 不再生成(抛出异常的重载里仍有)。
    self.assertNotIn('  }\n  return nullptr;', self.source)

  def test_throwing_create_delegates_to_check(self):
    self.assertIn('if (!Check(isolate, v8_value)) {\n'
                  '    ThrowTypeErrorNotOfType(exception_state, '
                  'UnionNameInIDL());\n'
                  '    return nullptr;\n'
                  '  }\n'
                  '  return Create(isolate, v8_value);', self.source)

  def test_check_accepts_any_value_when_a_member_does(self):
    self.assertIn('bool V8UnionRequestOrUSVString::Check(v8::Isolate*,\n',
                  self.source)
    self.assertIn('return true;', self.source)
    self.assertNotIn('return false;', self.source)

  def test_to_v8_switches_on_content_type(self):
    self.assertIn('switch (content_type_) {', self.source)
    self.assertIn('case ContentType::kRequest:\n'
                  '      return embd::ToV8Traits<Request>::ToV8(script_state, '
                  'member_request_.Get());', self.source)
    self.assertIn('case ContentType::kUSVString:\n'
                  '      return embd::ToV8Traits<embd::String>::ToV8('
                  'script_state, member_usv_string_);', self.source)
    self.assertIn('return v8::Null(script_state->GetIsolate());', self.source)

  def test_trace_and_clear(self):
    self.assertIn('visitor->Trace(member_request_);\n'
                  '  embd::UnionBase::Trace(visitor);', self.source)
    self.assertIn('void V8UnionRequestOrUSVString::Clear() {\n'
                  '  member_request_.Clear();\n'
                  '  member_usv_string_ = embd::String();\n'
                  '}', self.source)

  def test_set_definitions(self):
    self.assertIn('void V8UnionRequestOrUSVString::Set(const embd::String& '
                  'value) {\n'
                  '  Clear();\n'
                  '  member_usv_string_ = value;\n'
                  '  content_type_ = ContentType::kUSVString;\n'
                  '}', self.source)


class UnionPrimitiveTest(UnionTestCase):
  """数值 / 布尔 / undefined / object / any 成员。"""

  def test_primitive_union_members(self):
    union_def = _UnionDefOf('typedef (boolean or long) BoolOrLong;\n',
                            'BoolOrLong')
    header = generate_union_header(union_def, 'dweb')
    source = generate_union_source(union_def, 'dweb')
    self.assertIn('enum class ContentType { kBoolean, kLong };', header)
    self.assertIn('bool member_boolean_;', header)
    self.assertIn('int32_t member_long_;', header)
    self.assertIn('bool IsBoolean() const { return content_type_ == '
                  'ContentType::kBoolean; }', header)
    self.assertIn('void Set(int32_t value) {', header)
    # 布尔在数值之前(Web IDL 12 -> 13), 没有兜底成员: 都不匹配则抛 TypeError。
    boolean_pos = source.index('if (v8_value->IsBoolean())')
    number_pos = source.index('if (v8_value->IsNumber())')
    self.assertLess(boolean_pos, number_pos)
    self.assertIn('return nullptr;', source)
    self.assertIn("ThrowTypeErrorNotOfType(exception_state, "
                  "UnionNameInIDL());", source)
    self.assertIn('bool V8UnionBooleanOrLong::Check(v8::Isolate*,\n', source)
    self.assertIn('  return false;\n}', source)

  def test_string_member_is_dispatched_last(self):
    # 声明顺序是 (DOMString or boolean), 但字符串是兜底分支, 布尔要先检查。
    union_def = _UnionDefOf('typedef (DOMString or boolean) StringOrBool;\n',
                            'StringOrBool')
    source = generate_union_source(union_def, 'dweb')
    self.assertLess(source.index('if (v8_value->IsBoolean())'),
                    source.index('embd::V8GetArgValue<embd::String>'))
    self.assertIn('enum class ContentType { kDOMString, kBoolean };',
                  generate_union_header(union_def, 'dweb'))

  def test_undefined_object_any_members(self):
    union_def = _UnionDefOf(
        'typedef (undefined or object or Request) Mixed;\n', 'Mixed')
    header = generate_union_header(union_def, 'dweb')
    source = generate_union_source(union_def, 'dweb')
    self.assertIn('enum class ContentType { kUndefined, kObject, kRequest };',
                  header)
    self.assertIn('embd::JSUndefined member_undefined_;', header)
    self.assertIn('embd::ScriptValue member_object_;', header)
    self.assertIn('#include "embedder/v8_traits.h"', header)
    self.assertIn('#include "embedder/script_value.h"', header)
    self.assertIn('if (v8_value->IsUndefined())', source)
    self.assertIn('if (v8_value->IsObject())', source)
    self.assertIn('if (V8Request::HasInstance(isolate, v8_value))', source)


class UnionNullableTest(UnionTestCase):
  """可空 union: kNull 成员 / nullptr 构造 / null 分支最先派发。"""

  @classmethod
  def setUpClass(cls):
    cls._saved_name_map = gen.g_name_map
    gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}
    cls.union_def = _UnionDefOf(
        'typedef (Request or USVString)? MaybeHeaders;\n', 'MaybeHeaders')
    cls.header = generate_union_header(cls.union_def, 'dweb')
    cls.source = generate_union_source(cls.union_def, 'dweb')

  @classmethod
  def tearDownClass(cls):
    gen.g_name_map = cls._saved_name_map

  def test_null_content_type_and_ctor(self):
    self.assertIn('enum class ContentType { kRequest, kUSVString, kNull };',
                  self.header)
    self.assertIn('explicit V8UnionRequestOrUSVStringOrNull(std::nullptr_t) '
                  ': content_type_(ContentType::kNull) {}', self.header)
    self.assertIn('bool IsNull() const { return content_type_ == '
                  'ContentType::kNull; }', self.header)
    self.assertIn('void Set(std::nullptr_t) {', self.header)

  def test_create_dispatches_null_first(self):
    self.assertLess(
        self.source.index('if (v8_value->IsNullOrUndefined()) {\n'
                          '    return embd::MakeThreadCppgcObject<'
                          'V8UnionRequestOrUSVStringOrNull>(nullptr);'),
        self.source.index('V8Request::HasInstance'))

  def test_to_v8_null_case(self):
    self.assertIn('case ContentType::kNull:\n'
                  '      return v8::Null(script_state->GetIsolate());',
                  self.source)

  def test_no_null_member_storage(self):
    self.assertNotIn('member_null_', self.header)


class UnionCompoundMemberTest(UnionTestCase):
  """sequence / 字典 / 另一个 union 成员。"""

  def test_sequence_member(self):
    union_def = _UnionDefOf(
        'typedef (Request or sequence<DOMString>) Seq;\n', 'Seq')
    header = generate_union_header(union_def, 'dweb')
    source = generate_union_source(union_def, 'dweb')
    self.assertIn('std::vector<embd::String> member_dom_string_sequence_;',
                  header)
    self.assertIn('#include <vector>', header)
    self.assertIn('const std::vector<embd::String>& '
                  'GetAsDOMStringSequence() const {', header)
    self.assertIn('if (v8_value->IsArray()) {', source)
    self.assertIn('embd::V8GetArgValue<std::vector<embd::String>>(', source)

  def test_sequence_of_interface_elements(self):
    union_def = _UnionDefOf(
        'typedef (Request or sequence<Event>) Events;\n', 'Events')
    header = generate_union_header(union_def, 'dweb')
    source = generate_union_source(union_def, 'dweb')
    self.assertIn('std::vector<Event*> member_event_sequence_;', header)
    self.assertIn('#include "event.h"', source)
    self.assertIn('#include "v8_event.h"', source)
    self.assertIn('if (v8_value->IsArray()) {', source)

  def test_dictionary_member(self):
    union_def = _UnionDefOf(
        'typedef (Request or ParamsOptional) Value;\n', 'Value')
    header = generate_union_header(union_def, 'dweb')
    source = generate_union_source(union_def, 'dweb')
    self.assertIn('class V8ParamsOptional;', header)
    self.assertIn('cppgc::Member<V8ParamsOptional> member_params_optional_;',
                  header)
    self.assertIn('if (v8_value->IsObject()) {', source)
    self.assertIn('embd::V8GetArgValue<V8ParamsOptional>(', source)
    self.assertIn('#include "v8_params_optional.h"', source)
    self.assertIn('visitor->Trace(member_params_optional_);', source)

  def test_union_member_keeps_alias_include(self):
    definitions, _ = _ParseDefinitions(
        'typedef (Request or USVString) HeadersInit;\n'
        'typedef (Request or HeadersInit) HeadersLike;\n')
    gen.g_name_map['HeadersInit'] = {
        'type': 'v8_union', 'file_name': 'v8_union_request_usvstring',
        'class_name': 'V8UnionRequestOrUSVString', 'iface_name': 'HeadersInit'}
    nested = BuildUnionDef(_FindDefinition(definitions, 'HeadersLike'))
    self.assertEqual(nested.class_name,
                     'V8UnionRequestOrHeadersInit')
    header = generate_union_header(nested, 'dweb')
    # 别名不能前置声明: union 成员改为直接包含生成的 union 头文件。
    self.assertIn('#include "v8_union_request_usvstring.h"', header)
    self.assertNotIn('class HeadersInit;', header)
    self.assertIn('cppgc::Member<HeadersInit> member_headers_init_;', header)
    source = generate_union_source(nested, 'dweb')
    self.assertIn('HeadersInit::Check(isolate, v8_value)', source)
    self.assertIn('embd::V8GetArgValue<HeadersInit>(', source)


class UnionAliasTest(UnionTestCase):
  """多个 typedef 指向同一个 union: 一个类/文件, 全部别名。"""

  def test_aliases_are_merged_from_name_map(self):
    idl = ('typedef (Request or USVString) HeadersInit;\n'
           'typedef (Request or USVString) HeadersSource;\n')
    definitions, _ = _ParseDefinitions(idl)
    gen.g_name_map['HeadersInit'] = {
        'type': 'v8_union', 'file_name': 'v8_union_request_usvstring',
        'class_name': 'V8UnionRequestOrUSVString', 'iface_name': 'HeadersInit'}
    gen.g_name_map['HeadersSource'] = {
        'type': 'v8_union', 'file_name': 'v8_union_request_usvstring',
        'class_name': 'V8UnionRequestOrUSVString',
        'iface_name': 'HeadersSource'}
    union_def = BuildUnionDef(_FindDefinition(definitions, 'HeadersSource'))
    self.assertEqual(union_def.file_base, 'v8_union_request_usvstring')
    self.assertEqual(union_def.aliases, ['HeadersInit', 'HeadersSource'])
    header = generate_union_header(union_def, 'dweb')
    self.assertIn('using HeadersInit = V8UnionRequestOrUSVString;', header)
    self.assertIn('using HeadersSource = V8UnionRequestOrUSVString;', header)
    # 两个别名共用同一个类: 类只定义一次。
    self.assertEqual(
        header.count('class BASE_EXPORT V8UnionRequestOrUSVString final'),
        1)

  def test_distinct_unions_get_distinct_files(self):
    idl = ('typedef (Request or USVString) HeadersInit;\n'
           'typedef (Request or ParamsOptional) RequestInitValue;\n')
    definitions, _ = _ParseDefinitions(idl)
    first = BuildUnionDef(_FindDefinition(definitions, 'HeadersInit'))
    second = BuildUnionDef(_FindDefinition(definitions, 'RequestInitValue'))
    self.assertNotEqual(first.file_base, second.file_base)
    self.assertNotEqual(first.class_name, second.class_name)


class UnionFileGenerationTest(UnionTestCase):
  """GenerateV8UnionFiles / main(): 生成目录里的文件与 name map 条目。"""

  def test_generate_union_files_writes_header_and_source(self):
    union_def = _UnionDefOf(_UNION_DEMO_IDL, 'HeadersInit')
    out_dir = Path(tempfile.mkdtemp(prefix='idl_union_files_'))
    written = GenerateV8UnionFiles(union_def, 'dweb', out_dir, False)
    self.assertEqual(written, ['v8_union_request_usvstring.h',
                               'v8_union_request_usvstring.cpp'])
    self.assertTrue((out_dir / 'v8_union_request_usvstring.h').is_file())
    self.assertTrue((out_dir / 'v8_union_request_usvstring.cpp').is_file())
    header = (out_dir / 'v8_union_request_usvstring.h').read_text(
        encoding='utf-8')
    self.assertIn('using HeadersInit = V8UnionRequestOrUSVString;', header)

  def test_dry_run_writes_nothing(self):
    union_def = _UnionDefOf(_UNION_DEMO_IDL, 'HeadersInit')
    out_dir = Path(tempfile.mkdtemp(prefix='idl_union_dry_'))
    GenerateV8UnionFiles(union_def, 'dweb', out_dir, True)
    self.assertEqual(list(out_dir.iterdir()), [])

  def test_main_generates_union_files_and_name_map_entries(self):
    root = Path(tempfile.mkdtemp(prefix='idl_union_main_'))
    (root / 'union_demo.webidl').write_text(_END_TO_END_IDL, encoding='utf-8')
    out_dir = root / 'out'
    self.assertEqual(main(['--root-dir', str(root), '--gen-info-file',
                           '--output-dir', str(out_dir)]), 0)
    self.assertEqual(main(['--input', str(root / 'union_demo.webidl'),
                           '--root-dir', str(root),
                           '--output-dir', str(out_dir),
                           '--namespace', 'dweb']), 0)
    for name in ('v8_union_request_usvstring.h',
                 'v8_union_request_usvstring.cpp',
                 'v8_union_request_paramsoptional.h',
                 'v8_union_request_paramsoptional.cpp'):
      self.assertTrue((out_dir / name).is_file(), name)
    # 非 union typedef(DOMString)不生成 v8_union_*.h/.cpp。
    self.assertFalse((out_dir / 'v8_union_domstring.h').exists())

    name_map = json.loads((out_dir / 'interface_name_map.json').read_text(
        encoding='utf-8'))
    self.assertEqual(name_map['HeadersInit'], {
        'type': 'v8_union',
        'file_name': 'v8_union_request_usvstring',
        'class_name': 'V8UnionRequestOrUSVString',
        'iface_name': 'HeadersInit',
    })
    # 同一 union 的两个 typedef 共用同一个文件(xmake 侧按路径去重)。
    self.assertEqual(name_map['HeadersSource']['file_name'],
                     name_map['HeadersInit']['file_name'])
    self.assertEqual(name_map['RequestInitValue']['file_name'],
                     'v8_union_request_paramsoptional')

    header = (out_dir / 'v8_union_request_usvstring.h').read_text(
        encoding='utf-8')
    self.assertIn('using HeadersInit = V8UnionRequestOrUSVString;', header)
    self.assertIn('using HeadersSource = V8UnionRequestOrUSVString;', header)

    # 重复生成内容不变(单文件增量生成幂等)。
    first = (out_dir / 'v8_union_request_usvstring.cpp').read_text(
        encoding='utf-8')
    self.assertEqual(main(['--input', str(root / 'union_demo.webidl'),
                           '--root-dir', str(root),
                           '--output-dir', str(out_dir),
                           '--namespace', 'dweb']), 0)
    self.assertEqual(first, (out_dir / 'v8_union_request_usvstring.cpp')
                     .read_text(encoding='utf-8'))


class UnionBindingIntegrationTest(UnionTestCase):
  """接口 / 字典使用 union typedef 时的检查、转换与依赖头。"""

  def test_interface_arguments_and_returns_use_the_union_type(self):
    definitions, _ = _ParseDefinitions(_UNION_USER_IDL)
    gen.g_name_map['HeadersInit'] = {
        'type': 'v8_union', 'file_name': 'v8_union_request_usvstring',
        'class_name': 'V8UnionRequestOrUSVString', 'iface_name': 'HeadersInit'}
    iface = _FindDefinition(definitions, 'UnionUser')
    source = generate_v8_interface_source(iface, 'dweb', set(),
                                          None, 'union_user')
    self.assertIn('#include "v8_union_request_usvstring.h"', source)
    # 参数检查: ArgItem<别名>(UnionBase 的 concept 重载 -> Check())。
    self.assertIn('embd::ArgItem<HeadersInit>', source)
    self.assertIn('embd::V8GetArgValue<HeadersInit>(info, info[0])', source)
    # 可空('HeadersInit?')参数放行 JS null/undefined。
    self.assertIn('embd::NullableArgItem<HeadersInit>', source)
    # 返回值: union 指针为空即 JS null, 不需要 kNullable 标记。
    self.assertIn('embd::V8SetReturnValue(info, result);', source)
    self.assertNotIn('kNullable', source)

  def test_dictionary_field_of_union_type(self):
    definitions, _ = _ParseDefinitions(_DICT_UNION_IDL)
    gen.g_name_map['HeadersInit'] = {
        'type': 'v8_union', 'file_name': 'v8_union_request_usvstring',
        'class_name': 'V8UnionRequestOrUSVString', 'iface_name': 'HeadersInit'}
    dict_node = _FindDefinition(definitions, 'HeaderHolder')
    header = generate_dictionary_header(dict_node, 'dweb')
    source = generate_dictionary_source(dict_node, 'dweb')
    # union 别名指向生成类: 头文件前置声明生成类(依赖头在源文件)。
    self.assertIn('class V8UnionRequestOrUSVString;', header)
    self.assertNotIn('class HeadersInit;', header)
    self.assertIn('cppgc::Member<V8UnionRequestOrUSVString> headers;', header)
    # 字典成员同样是前置声明 + cppgc::Member(用 V8 前缀类名)。
    self.assertIn('class V8ParamsOptional;', header)
    self.assertIn('cppgc::Member<V8ParamsOptional> params_optional;', header)
    self.assertIn('#include "v8_union_request_usvstring.h"', source)
    self.assertIn('#include "v8_params_optional.h"', source)
    self.assertIn('visitor->Trace(headers);', source)


class InlineUnionNamingTest(UnionTestCase):
  """匿名 union(直接写在成员上): 类名/文件名同样只由成员类型决定。"""

  def test_inline_union_names_and_no_alias(self):
    union_def = BuildUnionDef(_FirstInlineUnionType(_INLINE_UNION_IDL))
    self.assertEqual(union_def.class_name, 'V8UnionRequestOrResultOptional')
    self.assertEqual(union_def.file_base, 'v8_union_request_resultoptional')
    self.assertEqual(union_def.idl_name, '(Request or ResultOptional)')
    self.assertEqual([member.name for member in union_def.members],
                     ['Request', 'ResultOptional'])
    # 没有 typedef 名字: 不生成 using 别名。
    self.assertEqual(union_def.aliases, [])
    self.assertNotIn('using ', generate_union_header(union_def, 'dweb'))

  def test_collect_union_types_dedups_and_keeps_order(self):
    definitions, _ = _ParseDefinitions(_INLINE_UNION_IDL)
    class_names = [UnionClassName(node)
                   for node in CollectUnionTypes(definitions)]
    # 属性 + 操作参数/返回值里的同一个 union 只收一次; 序列元素与可空 union
    # 是不同的类型(类名含 null 状态)。
    self.assertEqual(class_names, ['V8UnionRequestOrResultOptional',
                                   'V8UnionRequestOrEvent',
                                   'V8UnionRequestOrEventOrNull'])

  def test_inline_and_typedef_of_same_union_share_one_class(self):
    idl = ('typedef (Request or ResultOptional) HeadersInit;\n'
           '[Exposed=Window] interface User {\n'
           '  void testUnion((Request or ResultOptional) option);\n'
           '};\n')
    definitions, _ = _ParseDefinitions(idl)
    inline_type = _FirstInlineUnionType(idl)
    self.assertEqual(UnionClassName(inline_type),
                     'V8UnionRequestOrResultOptional')
    self.assertEqual(UnionFileBase(inline_type),
                     'v8_union_request_resultoptional')
    # typedef 别名来自本文件的 typedef + interface_name_map.json。
    file_aliases = UnionTypedefAliases(definitions)
    self.assertEqual(file_aliases,
                     {'V8UnionRequestOrResultOptional': ['HeadersInit']})
    gen.g_name_map['HeadersInit'] = {
        'type': 'v8_union', 'file_name': 'v8_union_request_resultoptional',
        'class_name': 'V8UnionRequestOrResultOptional', 'iface_name': 'HeadersInit'}
    aliases = UnionAliasNames('V8UnionRequestOrResultOptional',
                              file_aliases['V8UnionRequestOrResultOptional'])
    union_def = BuildUnionDef(inline_type, aliases=aliases)
    self.assertEqual(union_def.aliases, ['HeadersInit'])
    self.assertEqual(union_def.file_base, 'v8_union_request_resultoptional')
    self.assertIn('using HeadersInit = V8UnionRequestOrResultOptional;',
                  generate_union_header(union_def, 'dweb'))


class InlineUnionGenerationTest(UnionTestCase):
  """匿名 union 的生成: 头文件/源文件 + 接口与字典里的使用方法。"""

  @classmethod
  def setUpClass(cls):
    cls._saved_name_map = gen.g_name_map
    gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}
    cls.type_node = _FirstInlineUnionType(_INLINE_UNION_IDL)
    cls.union_def = BuildUnionDef(cls.type_node)
    cls.header = generate_union_header(cls.union_def, 'dweb')
    cls.source = generate_union_source(cls.union_def, 'dweb')

  @classmethod
  def tearDownClass(cls):
    gen.g_name_map = cls._saved_name_map

  def test_class_and_members(self):
    self.assertIn('class BASE_EXPORT V8UnionRequestOrResultOptional final '
                  ': public embd::UnionBase {', self.header)
    self.assertIn('enum class ContentType { kRequest, kResultOptional };',
                  self.header)
    self.assertIn('class Request;', self.header)
    self.assertIn('class V8ResultOptional;', self.header)
    self.assertIn('cppgc::Member<V8ResultOptional> member_result_optional_;',
                  self.header)
    self.assertIn('return "(Request or ResultOptional)";', self.header)

  def test_source_dispatches_interface_before_dictionary(self):
    self.assertIn('#include "request.h"', self.source)
    self.assertIn('#include "v8_request.h"', self.source)
    self.assertIn('#include "v8_result_optional.h"', self.source)
    self.assertLess(self.source.index('if (V8Request::HasInstance('),
                    self.source.index('if (v8_value->IsObject())'))

  def test_interface_binding_uses_the_union_class(self):
    definitions, _ = _ParseDefinitions(_INLINE_UNION_IDL)
    iface = _FindDefinition(definitions, 'InlineUnionUser')
    source = generate_v8_interface_source(iface, 'dweb', set(), None,
                                          'inline_union_user')
    self.assertIn('#include "v8_union_request_resultoptional.h"', source)
    # 参数检查/转换直接用生成的 union 类(UnionBase concept -> Check()).
    self.assertIn('embd::ArgItem<V8UnionRequestOrResultOptional>', source)
    self.assertIn('embd::V8GetArgValue<V8UnionRequestOrResultOptional>'
                  '(info, info[0])', source)
    # 属性 getter / 操作返回值: union 指针 -> V8SetReturnValue(空指针为 null)。
    self.assertIn('embd::V8SetReturnValue(info, result);', source)
    # 可空匿名 union ((Request or Event)?) 放行 JS null/undefined。
    self.assertIn('#include "v8_union_request_event_null.h"', source)
    self.assertIn('embd::NullableArgItem<V8UnionRequestOrEventOrNull>', source)
    # sequence<(Request or Event)> -> std::vector<V8UnionRequestOrEvent*>。
    self.assertIn('embd::ArgItem<std::vector<V8UnionRequestOrEvent*>>', source)

  def test_dictionary_field_of_inline_union(self):
    definitions, _ = _ParseDefinitions(_INLINE_UNION_DICT_IDL)
    dict_node = _FindDefinition(definitions, 'InlineUnionBag')
    header = generate_dictionary_header(dict_node, 'dweb')
    # 匿名 union 字段: 前置声明生成的 union 类(依赖头在源文件)
    self.assertIn('class V8UnionRequestOrResultOptional;', header)
    self.assertIn('cppgc::Member<V8UnionRequestOrResultOptional> option;',
                  header)
    self.assertNotIn('#include "v8_union_request_resultoptional.h"', header)
    source = generate_dictionary_source(dict_node, 'dweb')
    self.assertIn('#include "v8_union_request_resultoptional.h"', source)
    self.assertIn('visitor->Trace(option);', source)


class InlineUnionEndToEndTest(UnionTestCase):
  """main(): `void testUnion((Request or ResultOptional) option);`。"""

  _REQUEST_IDL = """\
[Exposed=Window] interface Request {
  readonly attribute DOMString url;
};
"""

  _TEST_IDL = """\
dictionary ResultOptional {
  DOMString url;
};

[Exposed=Window] interface Test {
  void testUnion((Request or ResultOptional) option);
};
"""

  def test_main_generates_and_registers_anonymous_union(self):
    root = Path(tempfile.mkdtemp(prefix='idl_union_inline_'))
    (root / 'request.webidl').write_text(self._REQUEST_IDL, encoding='utf-8')
    (root / 'test.webidl').write_text(self._TEST_IDL, encoding='utf-8')
    out_dir = root / 'out'
    self.assertEqual(main(['--root-dir', str(root), '--gen-info-file',
                           '--output-dir', str(out_dir)]), 0)
    self.assertEqual(main(['--input', str(root / 'test.webidl'),
                           '--root-dir', str(root),
                           '--output-dir', str(out_dir),
                           '--namespace', 'dweb']), 0)

    header_path = out_dir / 'v8_union_request_resultoptional.h'
    source_path = out_dir / 'v8_union_request_resultoptional.cpp'
    self.assertTrue(header_path.is_file())
    self.assertTrue(source_path.is_file())
    header = header_path.read_text(encoding='utf-8')
    self.assertIn('class BASE_EXPORT V8UnionRequestOrResultOptional final',
                  header)
    # 匿名 union 没有 typedef 别名。
    self.assertNotIn('using ', header)
    source = source_path.read_text(encoding='utf-8')
    self.assertIn('#include "request.h"', source)      # 接口成员
    self.assertIn('#include "v8_request.h"', source)
    self.assertIn('#include "v8_result_optional.h"', source)  # 字典成员

    name_map = json.loads((out_dir / 'interface_name_map.json').read_text(
        encoding='utf-8'))
    self.assertEqual(name_map['V8UnionRequestOrResultOptional'], {
        'type': 'v8_union',
        'file_name': 'v8_union_request_resultoptional',
        'class_name': 'V8UnionRequestOrResultOptional',
        'iface_name': 'V8UnionRequestOrResultOptional',
        'anonymous': True,
    })
    # typedef 命名的 union 不会额外登记一份匿名映射项。
    self.assertNotIn('V8UnionResultOptional', name_map)

    binding = (out_dir / 'v8_test.cpp').read_text(encoding='utf-8')
    self.assertIn('#include "v8_union_request_resultoptional.h"', binding)
    self.assertIn('embd::CheckRequireArgs<'
                  'embd::ArgItem<V8UnionRequestOrResultOptional>>(info)',
                  binding)
    self.assertIn('auto&& arg_0{embd::V8GetArgValue<'
                  'V8UnionRequestOrResultOptional>(info, info[0])};', binding)
    self.assertIn('receiver->TestUnion(arg_0);', binding)


if __name__ == '__main__':
  unittest.main(verbosity=2)
