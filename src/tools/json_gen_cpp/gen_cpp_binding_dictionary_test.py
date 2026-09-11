#!/usr/bin/env python3
"""json_gen_cpp 字典(dictionary)绑定命名测试: V8 前缀类名 + v8_ 前缀文件名。

生成的 dictionary 绑定与接口桥接/联合类型保持同一套命名:

    "dictionaries": [ { "name": "ResultOptional", ... } ]
      ->  v8_result_optional.h/.cpp
          class V8ResultOptional
          using ResultOptional = V8ResultOptional;   // 兼容别名

覆盖:
  * 文件/类名: v8_{name_lower}.h/.cpp + V8{Name}, 头文件末尾的兼容别名;
  * 字段: 对象字段用生成类名(V8ParamsOptional / V8Union...) + 前置声明 +
    cppgc::Member, 数组字段 std::vector<V8ParamsOptional*>;
  * 源文件: 类名/文件名/依赖头(#include "v8_params_optional.h");
  * interface_name_map.json 的 v8_dictionary 条目(file_name/class_name 带前缀),
    xmake 规则据此把 v8_{name}.cpp 加入编译;
  * 接口绑定仍用别名做参数类型(手写实现可继续用原名)。

Run from src/tools/json_gen_cpp/:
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
    InterfaceDef,
    generate_dictionary_header,
    generate_dictionary_source,
    generate_v8_bindings_source,
    main,
)

_DEF = {
    "namespace": "dweb",
    "interface": {"name": "DictionaryUser", "class_name": "DictionaryUser",
                  "parent": None, "Exposed": ["Window"]},
    "dictionaries": [
        {
            "name": "ParamsOptional",
            "fields": [{"name": "value", "type": "uint32",
                        "default_value": 0}],
        },
        {
            "name": "ResultOptional",
            "fields": [
                {"name": "url", "type": "string"},
                {"name": "params_optional", "type": "ParamsOptional"},
                {"name": "more_params", "type": "array<ParamsOptional>"},
            ],
        },
    ],
    "operations": [
        {"name": "apply", "args": ["ParamsOptional"], "return": None},
        {"name": "getResult", "args": [], "return": "ResultOptional"},
    ],
}

_NAME_MAP = {
    'ParamsOptional': {'type': 'v8_dictionary', 'file_name': 'v8_params_optional',
                       'class_name': 'V8ParamsOptional',
                       'iface_name': 'ParamsOptional'},
    'ResultOptional': {'type': 'v8_dictionary', 'file_name': 'v8_result_optional',
                       'class_name': 'V8ResultOptional',
                       'iface_name': 'ResultOptional'},
}


class DictionaryTestCase(unittest.TestCase):
    """共用夹具: interface_name_map.json 的 v8_dictionary 条目。"""

    def setUp(self):
        self._saved_name_map = dict(gen.g_name_map)
        gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}

    def tearDown(self):
        gen.g_name_map = self._saved_name_map

    def _dictionary(self, name: str) -> dict:
        for dictionary in _DEF["dictionaries"]:
            if dictionary["name"] == name:
                return dictionary
        raise AssertionError('dictionary %s not found' % name)


class DictionaryNamingTest(DictionaryTestCase):
    """v8_{name_lower}.h/.cpp + class V8{Name}(生成代码用生成类名)。"""

    def test_header_class_name(self):
        header = generate_dictionary_header(InterfaceDef(_DEF),
                                        self._dictionary('ResultOptional'))
        self.assertIn('class BASE_EXPORT V8ResultOptional final '
                      ': public embd::DictionaryBase {', header)
        self.assertIn('V8ResultOptional() = default;', header)
        self.assertIn('static V8ResultOptional* Create(', header)
        # 旧类名不再作为别名出现
        self.assertNotIn('using ResultOptional', header)
        # 字段: 对象字段用生成类名 + 前置声明 + cppgc::Member
        self.assertIn('class V8ParamsOptional;', header)
        self.assertIn('cppgc::Member<V8ParamsOptional> params_optional;', header)
        # 数组字段: 生成类名 + 指针元素(按值存放)
        self.assertIn('std::vector<V8ParamsOptional*> more_params;', header)

    def test_source_class_name_and_includes(self):
        source = generate_dictionary_source(InterfaceDef(_DEF),
                                        self._dictionary('ResultOptional'))
        self.assertIn('#include "v8_result_optional.h"', source)
        self.assertIn('#include "v8_params_optional.h"', source)
        self.assertIn('V8ResultOptional* V8ResultOptional::Create(', source)
        self.assertIn('void V8ResultOptional::Trace(', source)
        self.assertNotIn('ResultOptional* ResultOptional::', source)

    def test_union_field_uses_generated_class(self):
        data = {
            "namespace": "dweb",
            "interface": {"name": "Bag", "class_name": "Bag", "parent": None},
            "unions": [{"name": "ValueInit",
                        "members": ["ParamsOptional", "ResultOptional"]}],
            "dictionaries": [{
                "name": "Bag",
                "fields": [{"name": "value", "type": "ValueInit"}],
            }],
        }
        gen.register_union_declarations(data)
        defn = InterfaceDef(data)
        header = generate_dictionary_header(defn, data["dictionaries"][0])
        self.assertIn('class V8UnionParamsOptionalOrResultOptional;', header)
        self.assertIn('cppgc::Member<V8UnionParamsOptionalOrResultOptional> '
                      'value;', header)
        source = generate_dictionary_source(defn, data["dictionaries"][0])
        self.assertIn(
            '#include "v8_union_paramsoptional_resultoptional.h"', source)


class DictionaryEndToEndTest(DictionaryTestCase):
    """main(): 生成文件与 interface_name_map.json 的 v8_dictionary 条目。"""

    def test_main_generates_prefixed_files_and_name_map(self):
        root = Path(tempfile.mkdtemp(prefix='json_dictionary_main_'))
        (root / 'dictionary_user.json').write_text(json.dumps(_DEF, indent=2),
                                               encoding='utf-8')
        out_dir = root / 'out'
        saved = sys.argv
        try:
            for extra in (['--gen-info-file'],
                          ['--input', str(root / 'dictionary_user.json')]):
                sys.argv = ['gen_cpp_binding.py', '--root-dir', str(root),
                            '--output-dir', str(out_dir)] + extra
                main()
        finally:
            sys.argv = saved

        for name in ('v8_params_optional.h', 'v8_params_optional.cpp',
                     'v8_result_optional.h', 'v8_result_optional.cpp'):
            self.assertTrue((out_dir / name).is_file(), name)
        self.assertFalse((out_dir / 'result_optional.h').exists())
        header = (out_dir / 'v8_result_optional.h').read_text(encoding='utf-8')
        self.assertIn('class BASE_EXPORT V8ResultOptional final', header)
        self.assertNotIn('using ResultOptional', header)

        name_map = json.loads((out_dir / 'interface_name_map.json').read_text(
            encoding='utf-8'))
        self.assertEqual(name_map['ResultOptional'], {
            'type': 'v8_dictionary',
            'file_name': 'v8_result_optional',
            'class_name': 'V8ResultOptional',
            'iface_name': 'ResultOptional',
        })


class DictionaryBindingIntegrationTest(DictionaryTestCase):
    """接口绑定: 参数类型/依赖头都用生成类名与 v8_ 前缀文件名。"""

    def test_interface_uses_generated_class_and_prefixed_include(self):
        defn = InterfaceDef(_DEF)
        source = generate_v8_bindings_source(defn)
        self.assertIn('#include "v8_params_optional.h"', source)
        self.assertIn('#include "v8_result_optional.h"', source)
        self.assertIn('embd::ArgItem<V8ParamsOptional>', source)
        self.assertIn('embd::V8GetArgValue<V8ParamsOptional>(info, info[0])',
                      source)
        self.assertIn('embd::V8SetReturnValue(info, result);', source)


if __name__ == '__main__':
    unittest.main(verbosity=2)
