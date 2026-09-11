#!/usr/bin/env python3
# Copyright 2025 The QtV8 Authors
# Use of this source code is governed by a BSD-style license that can be
# found in the LICENSE file.

"""Unit tests: dictionary 绑定命名(V8 前缀类名 + v8_ 前缀文件名)。

生成的 dictionary(字典)绑定与接口桥接/联合类型保持同一套命名:

    dictionary ResultOptional  ->  v8_result_optional.h/.cpp
                                   class V8ResultOptional
                                   using ResultOptional = V8ResultOptional;  // 兼容别名

覆盖:
  * 文件/类名: v8_{name_lower}.h/.cpp + V8{Name}, 头文件末尾的兼容别名;
  * 字段: 对象字段用生成类名(V8ParamsOptional)+ 前置声明 + cppgc::Member,
    数组字段 std::vector<V8ParamsOptional*>(依赖头在源文件);
  * 源文件: 类名/文件名/依赖头(#include "v8_params_optional.h");
  * interface_name_map.json 的 v8_dictionary 条目(file_name/class_name 带前缀),
    xmake 规则据此把 v8_{name}.cpp 加入编译;
  * 接口绑定仍用别名做参数类型(手写实现可继续用原名)。

Run from src/tools/idl_gen_cpp/:
    python -m unittest gen_cpp_binding_dictionary_test -v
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
    GenerateV8DictionaryFiles,
    generate_dictionary_header,
    generate_dictionary_source,
    generate_v8_interface_source,
    main,
)
from utils import ParseIDLFiles  # noqa: E402

_DICTIONARY_IDL = """\
dictionary ParamsOptional {
  unsigned long value = 0;
};

dictionary ResultOptional {
  DOMString url;
  ParamsOptional params_optional;
  sequence<ParamsOptional> more_params;
};
"""

_INTERFACE_IDL = """\
[Exposed=Window] interface DictionaryUser {
  void apply(ParamsOptional params_optional);
  ResultOptional getResult();
};
"""


def _ParseDefinitions(idl_text: str):
  tmp_dir = tempfile.mkdtemp(prefix='idl_dictionary_test_')
  idl_file = Path(tmp_dir) / 'dictionary_demo.webidl'
  idl_file.write_text(idl_text, encoding='utf-8')
  _, parsed, _ = ParseIDLFiles(tmp_dir)
  assert parsed, 'test .webidl failed to parse'
  return parsed[0][1].definitions


def _FindDefinition(definitions, name: str):
  for defn in definitions:
    if getattr(defn, 'name', None) == name:
      return defn
  raise AssertionError('definition %s not found' % name)


class DictionaryFixtureTest(unittest.TestCase):
  """共用夹具: interface_name_map.json 里的 v8_dictionary 条目(带 V8/v8_ 前缀)。"""

  def setUp(self):
    self._saved_name_map = dict(gen.g_name_map)
    gen.g_name_map = {
        'ParamsOptional': {'type': 'v8_dictionary',
                           'file_name': 'v8_params_optional',
                           'class_name': 'V8ParamsOptional',
                           'iface_name': 'ParamsOptional'},
        'ResultOptional': {'type': 'v8_dictionary',
                           'file_name': 'v8_result_optional',
                           'class_name': 'V8ResultOptional',
                           'iface_name': 'ResultOptional'},
    }

  def tearDown(self):
    gen.g_name_map = self._saved_name_map


class DictionaryNamingTest(DictionaryFixtureTest):
  """v8_{name_lower}.h/.cpp + class V8{Name}(生成代码用生成类名)。"""

  @classmethod
  def setUpClass(cls):
    cls.definitions = _ParseDefinitions(_DICTIONARY_IDL)

  def test_header_class_name(self):
    dict_node = _FindDefinition(self.definitions, 'ResultOptional')
    header = generate_dictionary_header(dict_node, 'dweb')
    self.assertIn('class BASE_EXPORT V8ResultOptional final '
                  ': public embd::DictionaryBase {', header)
    self.assertIn('V8ResultOptional() = default;', header)
    self.assertIn('static V8ResultOptional* Create(', header)
    # 旧类名不再作为别名出现
    self.assertNotIn('using ResultOptional', header)
    # 字段: 对象字段用生成类名 + 前置声明 + cppgc::Member
    self.assertIn('class V8ParamsOptional;', header)
    self.assertIn('cppgc::Member<V8ParamsOptional> params_optional;', header)
    self.assertIn('#include "embedder/emb_string.h"', header)
    # 数组字段: 生成类名 + 指针元素(按值存放)
    self.assertIn('std::vector<V8ParamsOptional*> more_params;', header)
    self.assertNotIn('cppgc::Member<V8ParamsOptional> more_params;', header)

  def test_source_class_name_and_includes(self):
    dict_node = _FindDefinition(self.definitions, 'ResultOptional')
    source = generate_dictionary_source(dict_node, 'dweb')
    # 源文件包含自己(带 v8_ 前缀)与字段依赖头
    self.assertIn('#include "v8_result_optional.h"', source)
    self.assertIn('#include "v8_params_optional.h"', source)
    self.assertIn('V8ResultOptional* V8ResultOptional::Create(', source)
    self.assertIn('void V8ResultOptional::Trace(', source)
    self.assertIn('const void* V8ResultOptional::TemplateKey() const {', source)
    self.assertNotIn('ResultOptional* ResultOptional::', source)

  def test_generate_files_uses_prefixed_names(self):
    dict_node = _FindDefinition(self.definitions, 'ParamsOptional')
    out_dir = Path(tempfile.mkdtemp(prefix='idl_dictionary_files_'))
    written = GenerateV8DictionaryFiles(dict_node, 'dweb', out_dir, False)
    self.assertEqual(written, ['v8_params_optional.h', 'v8_params_optional.cpp'])
    header = (out_dir / 'v8_params_optional.h').read_text(encoding='utf-8')
    self.assertIn('class BASE_EXPORT V8ParamsOptional final', header)
    self.assertNotIn('using ParamsOptional', header)


class DictionaryEndToEndTest(unittest.TestCase):
  """main(): 生成文件与 interface_name_map.json 的 v8_dictionary 条目。"""

  def _run(self):
    root = Path(tempfile.mkdtemp(prefix='idl_dictionary_main_'))
    (root / 'dictionary_demo.webidl').write_text(_DICTIONARY_IDL, encoding='utf-8')
    out_dir = root / 'out'
    self.assertEqual(main(['--root-dir', str(root), '--gen-info-file',
                           '--output-dir', str(out_dir)]), 0)
    self.assertEqual(main(['--input', str(root / 'dictionary_demo.webidl'),
                           '--root-dir', str(root),
                           '--output-dir', str(out_dir),
                           '--namespace', 'dweb']), 0)
    return out_dir

  def test_main_generates_prefixed_files_and_name_map(self):
    out_dir = self._run()
    for name in ('v8_params_optional.h', 'v8_params_optional.cpp',
                 'v8_result_optional.h', 'v8_result_optional.cpp'):
      self.assertTrue((out_dir / name).is_file(), name)
    # 旧文件名不再生成
    self.assertFalse((out_dir / 'result_optional.h').exists())
    name_map = json.loads((out_dir / 'interface_name_map.json').read_text(
        encoding='utf-8'))
    self.assertEqual(name_map['ResultOptional'], {
        'type': 'v8_dictionary',
        'file_name': 'v8_result_optional',
        'class_name': 'V8ResultOptional',
        'iface_name': 'ResultOptional',
    })
    self.assertEqual(name_map['ParamsOptional']['file_name'],
                     'v8_params_optional')
    self.assertEqual(name_map['ParamsOptional']['class_name'],
                     'V8ParamsOptional')


class DictionaryBindingIntegrationTest(DictionaryFixtureTest):
  """接口绑定: 参数类型/依赖头都用生成类名与 v8_ 前缀文件名。"""

  def test_interface_uses_generated_class_and_prefixed_include(self):
    definitions = _ParseDefinitions(_DICTIONARY_IDL + _INTERFACE_IDL)
    iface = _FindDefinition(definitions, 'DictionaryUser')
    source = generate_v8_interface_source(iface, 'dweb', set(), None,
                                          'dictionary_user')
    self.assertIn('#include "v8_params_optional.h"', source)
    self.assertIn('#include "v8_result_optional.h"', source)
    # 参数检查/转换用生成类名(与手写实现签名一致)
    self.assertIn('embd::ArgItem<V8ParamsOptional>', source)
    self.assertIn('embd::V8GetArgValue<V8ParamsOptional>(info, info[0])',
                  source)
    self.assertIn('embd::V8SetReturnValue(info, result);', source)


if __name__ == '__main__':
  unittest.main(verbosity=2)
