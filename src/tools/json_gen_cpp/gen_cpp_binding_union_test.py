#!/usr/bin/env python3
"""json_gen_cpp 联合类型(union)单元测试。

json 定义里联合类型有两种写法(与 webidl/idl 的 union 同义):

  1) 直接写在成员类型上(匿名联合类型):

        "args": [ "(Request or ResultOptional)" ]
        "return": "(Request or USVString)"
        { "name": "headers", "type": "(Request or USVString)" }

  2) 在 `unions` 段声明命名联合类型(与 dictionaries 并列, 对应 idl 的 union typedef):

        "unions": [ { "name": "HeadersInit",
                      "members": [ "Request", "USVString" ] } ]

     生成同一个 union 类/文件, 并加 `using HeadersInit = V8Union...;`;
     别名登记进 interface_name_map.json, 其它位置可直接把 HeadersInit 当类型名。

两种写法都与 idl 工具链一致: 生成 v8_union_{members}.h/.cpp(联合类型类
V8Union{A}Or{B}, Create/Check 实现 Web IDL 联合类型转换算法, ToV8 转回 JS 值);
类名/文件名只由成员类型决定, 同一条 union 写在哪里都只生成一份类与文件。

覆盖:
  * 类型解析/命名: (A or B) / 嵌套联合展开 / 可空 '?' / 成员名与文件名;
  * unions 段: members / type / nullable 三种声明形式、别名与映射项、
    别名当类型名(参数·返回值·字典字段)、声明与内联共用一份文件;
  * 代码生成: 成员种类(接口·字典·回调·字符串·数值·布尔·any·object /
    array / promise)、派发顺序、Create 异常分支、Check 谓词链、ToV8/Trace/Clear;
  * 衔接: 参数检查/转换(ArgItem/V8GetArgValue)、可空参数(NullableArgItem)、
    返回值(V8SetReturnValue)、字典字段(cppgc::Member)、依赖头;
  * interface_name_map.json 的 v8_union 条目(声明 → 别名键; 匿名 → 类名键);
  * 端到端 main() 生成;
  * 跨工具链一致性: 同一 union(含声明/typedef 产生的别名)在 json 与 idl 两条
    工具链里生成的 .h/.cpp 逐字节相同(模板见 code_template.UNION_*, 必须同步)。

Run from src/tools/json_gen_cpp/:
    python -m unittest gen_cpp_binding_union_test -v
"""

from __future__ import annotations

import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import gen_cpp_binding as gen  # noqa: E402
from gen_cpp_binding import (  # noqa: E402
    InterfaceDef,
    UnionDef,
    collect_union_types,
    generate_dictionary_header,
    generate_dictionary_source,
    generate_union_header,
    generate_union_source,
    generate_v8_bindings_source,
    main,
    register_union_declarations,
    union_declared_aliases,
)
from type_map import (  # noqa: E402
    IDLType,
    UnionClassName,
    UnionFileBase,
    UnionIdlName,
    UnionMemberNames,
    get_absolute_idl_type,
    get_define_cpp_type,
    get_type_cpp,
    get_union_type,
    is_nullable_arg_type,
    is_union_type,
    parse_union_declaration,
    union_declaration_name,
)

# 已知类型映射(interface_name_map.json 的一部分): 联合类型成员按它区分
# 接口 / 字典 / 另一个联合类型。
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
    'ResultOptional': {'type': 'v8_dictionary',
                       'file_name': 'v8_result_optional',
                       'class_name': 'V8ResultOptional',
                       'iface_name': 'ResultOptional'},
    'ParamsOptional': {'type': 'v8_dictionary',
                       'file_name': 'v8_params_optional',
                       'class_name': 'V8ParamsOptional',
                       'iface_name': 'ParamsOptional'},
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

_INLINE_UNION_DEF = {
    "namespace": "dweb",
    "interface": {"name": "InlineUnionUser", "class_name": "InlineUnionUser",
                  "parent": None, "Exposed": ["Window"]},
    "attributes": [
        {"name": "option", "return": "(Request or ResultOptional)"},
    ],
    "operations": [
        {"name": "testUnion", "args": ["(Request or ResultOptional)"],
         "return": None},
        {"name": "getOption", "args": [], "return": "(Request or ResultOptional)"},
        {"name": "many", "args": ["array<(Request or Event)>"], "return": None},
        {"name": "maybe", "args": ["(Request or Event)?"], "return": None},
    ],
}

_DICTIONARY_UNION_DEF = {
    "namespace": "dweb",
    "interface": {"name": "InlineUnionBag", "class_name": "InlineUnionBag",
                  "parent": None},
    "dictionaries": [{
        "name": "InlineUnionBag",
        "fields": [
            {"name": "option", "type": "(Request or ResultOptional)"},
            {"name": "label", "type": "string"},
        ],
    }],
}


class UnionTestCase(unittest.TestCase):
    """共用夹具: 设置 g_name_map(成员种类判定依赖它)。"""

    def setUp(self):
        self._saved_name_map = dict(gen.g_name_map)
        gen.g_name_map = {name: dict(info) for name, info in _NAME_MAP.items()}

    def tearDown(self):
        gen.g_name_map = self._saved_name_map


class UnionTypeParseTest(unittest.TestCase):
    """type_map: "(A or B)" 的解析与命名(与 idl 工具链逐字一致)。"""

    def test_union_kind_and_members(self):
        t = IDLType("(Request or USVString)")
        self.assertEqual(t.kind, "union")
        self.assertEqual(t.name, "union")
        self.assertFalse(t.nullable)
        self.assertIsNone(t.inner)
        self.assertEqual([m.name for m in t.members],
                         ["Request", "USVString"])
        self.assertTrue(is_union_type("(Request or USVString)"))
        self.assertFalse(is_union_type("Foo"))
        self.assertIsNotNone(get_union_type("(A or B)"))
        self.assertIsNone(get_union_type("Foo"))

    def test_class_and_file_names(self):
        text = "(Request or USVString)"
        self.assertEqual(UnionClassName(IDLType(text)),
                         "V8UnionRequestOrUSVString")
        self.assertEqual(UnionFileBase(IDLType(text)),
                         "v8_union_request_usvstring")
        self.assertEqual(UnionIdlName(IDLType(text)), "(Request or USVString)")
        # 与 idl 侧同样的命名: 基础类型转 Pascal, 字符串类型沿用名字
        self.assertEqual(UnionClassName(IDLType("(boolean or unsigned long long)")),
                         "V8UnionBooleanOrUnsignedLongLong")
        self.assertEqual(UnionFileBase(IDLType("(boolean or unsigned long long)")),
                         "v8_union_boolean_unsignedlonglong")
        self.assertEqual(UnionClassName(IDLType("(string or long)")),
                         "V8UnionStringOrLong")
        self.assertEqual(UnionClassName(IDLType("(DOMString or USVString)")),
                         "V8UnionDOMStringOrUSVString")

    def test_nested_unions_are_flattened(self):
        for text in ("((Request or USVString) or Event)",
                     "(Request or (USVString or Event))"):
            t = IDLType(text)
            self.assertEqual(UnionClassName(t),
                             "V8UnionRequestOrUSVStringOrEvent")
            self.assertEqual(UnionFileBase(t),
                             "v8_union_request_usvstring_event")
            self.assertEqual(UnionIdlName(t), "(Request or USVString or Event)")
        # 重复成员去重
        self.assertEqual(UnionMemberNames(IDLType("(Request or (Request or Event))")),
                         ["Request", "Event"])

    def test_nullable_union(self):
        t = IDLType("(Request or USVString)?")
        self.assertTrue(t.nullable)
        self.assertEqual(UnionClassName(t), "V8UnionRequestOrUSVStringOrNull")
        self.assertEqual(UnionFileBase(t), "v8_union_request_usvstring_null")
        self.assertEqual(UnionIdlName(t), "(Request or USVString)?")
        self.assertTrue(is_nullable_arg_type("(Request or USVString)?"))
        self.assertFalse(is_nullable_arg_type("(Request or USVString)"))
        # 成员可空同样使联合包含 null
        self.assertEqual(UnionClassName(IDLType("(Request? or long)")),
                         "V8UnionRequestOrLongOrNull")

    def test_cpp_types(self):
        text = "(Request or ResultOptional)"
        self.assertEqual(get_type_cpp(text), "V8UnionRequestOrResultOptional")
        self.assertEqual(get_define_cpp_type(text), "V8UnionRequestOrResultOptional*")
        self.assertEqual(get_absolute_idl_type(text),
                         "V8UnionRequestOrResultOptional")
        self.assertEqual(get_type_cpp("optional (A or B)?"), "V8UnionAOrBOrNull")
        # 数组成员: 联合类型按指针存放
        self.assertEqual(get_type_cpp("array<(Request or Event)>"),
                         "std::vector<V8UnionRequestOrEvent*>")
        self.assertEqual(get_absolute_idl_type("array<(Request or Event)>"),
                         "V8UnionRequestOrEvent")

    def test_web_string_types_share_the_idl_vocabulary(self):
        # DOMString/ByteString/USVString 与 idl 工具链同名同映射
        for text in ("DOMString", "ByteString", "USVString"):
            self.assertEqual(get_type_cpp(text), "embd::String")
            self.assertEqual(IDLType(text).kind, "base")
        self.assertEqual(get_define_cpp_type("USVString"), "const embd::String&")
        self.assertTrue(is_nullable_arg_type("USVString?"))


class UnionTemplatesSyncTest(unittest.TestCase):
    """两条工具链的联合类型模板必须逐字一致(生成结果才可能字节相同)。"""

    def test_union_templates_are_identical(self):
        idl_path = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                '..', 'idl_gen_cpp', 'code_template.py')
        spec = importlib.util.spec_from_file_location('idl_code_template',
                                                      idl_path)
        idl_templates = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(idl_templates)
        import code_template as json_templates
        self.assertEqual(json_templates.UNION_HEADER, idl_templates.UNION_HEADER)
        self.assertEqual(json_templates.UNION_CPP, idl_templates.UNION_CPP)


class UnionCodegenTest(UnionTestCase):
    """生成内容: 头文件/源文件(与 idl 工具链同布局)。"""

    def test_header(self):
        union_def = UnionDef(IDLType("(Request or ResultOptional)"))
        header = generate_union_header(union_def, "dweb")
        self.assertIn("class BASE_EXPORT V8UnionRequestOrResultOptional final "
                      ": public embd::UnionBase {", header)
        self.assertIn("enum class ContentType { kRequest, kResultOptional };",
                      header)
        self.assertIn("return \"(Request or ResultOptional)\";", header)
        self.assertIn("class Request;", header)
        self.assertIn("class V8ResultOptional;", header)
        self.assertIn("cppgc::Member<V8ResultOptional> member_result_optional_;",
                      header)
        self.assertIn("explicit V8UnionRequestOrResultOptional(Request* value)",
                      header)
        self.assertIn("void Set(Request* value) {", header)
        self.assertIn("v8::Local<v8::Value> ToV8(embd::ScriptState* "
                      "script_state) const;", header)
        # json 侧没有 typedef 别名
        self.assertNotIn("using ", header)

    def test_source_interface_before_dictionary(self):
        union_def = UnionDef(IDLType("(Request or ResultOptional)"))
        source = generate_union_source(union_def, "dweb")
        self.assertIn('#include "request.h"', source)
        self.assertIn('#include "v8_request.h"', source)
        self.assertIn('#include "v8_result_optional.h"', source)
        self.assertIn("embd::V8GetArgValue<V8ResultOptional>(", source)
        self.assertIn("if (V8Request::HasInstance(isolate, v8_value)) {", source)
        self.assertIn("if (v8_value->IsObject()) {", source)
        self.assertLess(source.index("V8Request::HasInstance"),
                        source.index("v8_value->IsObject()"))
        self.assertIn("ThrowTypeErrorNotOfType(exception_state, "
                      "UnionNameInIDL());", source)
        self.assertIn("visitor->Trace(member_request_);", source)
        self.assertIn("embd::UnionBase::Trace(visitor);", source)

    def test_string_member_is_last_resort(self):
        union_def = UnionDef(IDLType("(string or boolean)"))
        source = generate_union_source(union_def, "dweb")
        self.assertLess(source.index("if (v8_value->IsBoolean())"),
                        source.index("embd::V8GetArgValue<embd::String>"))
        self.assertIn("bool V8UnionStringOrBoolean::Check(v8::Isolate*,", source)
        self.assertIn("  return true;\n}", source)

    def test_nullable_union(self):
        union_def = UnionDef(IDLType("(Request or USVString)?"))
        header = generate_union_header(union_def, "dweb")
        source = generate_union_source(union_def, "dweb")
        self.assertIn("enum class ContentType { kRequest, kUSVString, kNull };",
                      header)
        self.assertIn("explicit V8UnionRequestOrUSVStringOrNull(std::nullptr_t)",
                      header)
        self.assertIn("void Set(std::nullptr_t) {", header)
        self.assertIn("if (v8_value->IsNullOrUndefined()) {\n"
                      "    return embd::MakeThreadCppgcObject<"
                      "V8UnionRequestOrUSVStringOrNull>(nullptr);", source)

    def test_callback_and_array_members(self):
        callback_def = UnionDef(IDLType("(Request or function<OnCallback>)"))
        header = generate_union_header(callback_def, "dweb")
        source = generate_union_source(callback_def, "dweb")
        self.assertIn("cppgc::Member<OnCallback> member_on_callback_;", header)
        self.assertIn("if (v8_value->IsFunction()) {", source)
        self.assertIn('#include "on_callback.h"', source)
        array_def = UnionDef(IDLType("(Request or array<string>)"))
        array_header = generate_union_header(array_def, "dweb")
        array_source = generate_union_source(array_def, "dweb")
        self.assertIn("std::vector<embd::String> member_string_sequence_;",
                      array_header)
        self.assertIn("#include <vector>", array_header)
        self.assertIn("if (v8_value->IsArray()) {", array_source)
        self.assertIn("embd::V8GetArgValue<std::vector<embd::String>>(",
                      array_source)


class UnionCollectTest(UnionTestCase):
    """collect_union_types: 定义里各处(字段/参数/返回值/数组元素)的联合类型。"""

    def test_collects_and_dedups(self):
        defn = InterfaceDef(_INLINE_UNION_DEF)
        names = [UnionClassName(t) for t in collect_union_types(defn)]
        self.assertEqual(names, ["V8UnionRequestOrResultOptional",
                                 "V8UnionRequestOrEvent",
                                 "V8UnionRequestOrEventOrNull"])

    def test_dictionary_field_unions(self):
        defn = InterfaceDef(_DICTIONARY_UNION_DEF)
        names = [UnionClassName(t) for t in collect_union_types(defn)]
        self.assertEqual(names, ["V8UnionRequestOrResultOptional"])

    def test_nested_union_inside_array_element(self):
        data = {
            "namespace": "dweb",
            "interface": {"name": "Deep", "class_name": "Deep", "parent": None},
            "operations": [{"name": "f",
                            "args": ["array<array<(Request or Event)>>"],
                            "return": None}],
        }
        names = [UnionClassName(t)
                 for t in collect_union_types(InterfaceDef(data))]
        self.assertEqual(names, ["V8UnionRequestOrEvent"])


class UnionBindingIntegrationTest(UnionTestCase):
    """接口/字典使用联合类型: 检查、转换、依赖头。"""

    def test_interface_arguments_and_returns(self):
        defn = InterfaceDef(_INLINE_UNION_DEF)
        source = generate_v8_bindings_source(defn)
        self.assertIn('#include "v8_union_request_resultoptional.h"', source)
        self.assertIn("embd::ArgItem<V8UnionRequestOrResultOptional>", source)
        self.assertIn("embd::V8GetArgValue<V8UnionRequestOrResultOptional>"
                      "(info, info[0])", source)
        self.assertIn("embd::V8SetReturnValue(info, return_value);", source)
        # (Request or Event)? -> NullableArgItem(放行 JS null/undefined)
        self.assertIn('#include "v8_union_request_event_null.h"', source)
        self.assertIn("embd::NullableArgItem<V8UnionRequestOrEventOrNull>",
                      source)
        # array<(Request or Event)> -> std::vector<V8UnionRequestOrEvent*>
        self.assertIn('#include "v8_union_request_event.h"', source)
        self.assertIn("embd::ArgItem<std::vector<V8UnionRequestOrEvent*>>",
                      source)

    def test_dependencies_include_the_union_class(self):
        defn = InterfaceDef(_INLINE_UNION_DEF)
        self.assertIn("V8UnionRequestOrResultOptional", defn.dependencies)
        self.assertIn("V8UnionRequestOrEvent", defn.dependencies)
        self.assertIn("V8UnionRequestOrEventOrNull", defn.dependencies)

    def test_dictionary_field_of_union_type(self):
        defn = InterfaceDef(_DICTIONARY_UNION_DEF)
        dictionary = _DICTIONARY_UNION_DEF["dictionaries"][0]
        header = generate_dictionary_header(defn, dictionary)
        source = generate_dictionary_source(defn, dictionary)
        # union 字段: 前置声明生成的 union 类(依赖头在源文件)
        self.assertIn("class V8UnionRequestOrResultOptional;", header)
        self.assertNotIn('#include "v8_union_request_resultoptional.h"',
                         header)
        self.assertIn("cppgc::Member<V8UnionRequestOrResultOptional> option;",
                      header)
        self.assertIn('#include "v8_union_request_resultoptional.h"', source)
        self.assertIn("visitor->Trace(option);", source)


class UnionEndToEndTest(UnionTestCase):
    """main(): 生成文件 + interface_name_map.json 的 v8_union 条目。"""

    _DEF = {
        "namespace": "dweb",
        "interface": {"name": "JsonUnionUser", "class_name": "JsonUnionUser",
                      "parent": None, "Exposed": ["Window"]},
        "operations": [
            {"name": "testUnion",
             "args": ["(Request or ResultOptional)"], "return": None},
            {"name": "testUnionType",
             "args": ["(ResultOptional or ParamsOptional)"], "return": None},
        ],
    }

    def _write_root(self):
        root = Path(tempfile.mkdtemp(prefix='json_union_main_'))
        (root / 'json_union_user.json').write_text(
            json.dumps(self._DEF, indent=2), encoding='utf-8')
        return root

    def test_main_generates_union_files_and_name_map(self):
        root = self._write_root()
        out_dir = root / 'out'
        sys.argv = ['gen_cpp_binding.py']
        self.assertEqual(main_for(root, out_dir, ['--gen-info-file']), 0)
        self.assertEqual(main_for(root, out_dir, [
            '--input', str(root / 'json_union_user.json')]), 0)

        for name in ('v8_union_request_resultoptional.h',
                     'v8_union_request_resultoptional.cpp',
                     'v8_union_resultoptional_paramsoptional.h',
                     'v8_union_resultoptional_paramsoptional.cpp'):
            self.assertTrue((out_dir / name).is_file(), name)
        header = (out_dir / 'v8_union_request_resultoptional.h').read_text(
            encoding='utf-8')
        self.assertIn("class BASE_EXPORT V8UnionRequestOrResultOptional final",
                      header)
        self.assertNotIn("using ", header)

        name_map = json.loads((out_dir / 'interface_name_map.json').read_text(
            encoding='utf-8'))
        self.assertEqual(name_map['V8UnionRequestOrResultOptional'], {
            'type': 'v8_union',
            'file_name': 'v8_union_request_resultoptional',
            'class_name': 'V8UnionRequestOrResultOptional',
            'iface_name': 'V8UnionRequestOrResultOptional',
            'anonymous': True,
        })
        self.assertEqual(name_map['__generator_version__'], 2)

        binding = (out_dir / 'v8_json_union_user.cpp').read_text(
            encoding='utf-8')
        self.assertIn('#include "v8_union_request_resultoptional.h"', binding)
        self.assertIn("embd::ArgItem<V8UnionRequestOrResultOptional>", binding)


class UnionDeclarationTest(UnionTestCase):
    """unions 段(与 dictionaries 并列): 声明命名联合类型 = idl 的 union typedef。

        "unions": [
          { "name": "HeadersInit", "members": [ "Request", "USVString" ] },
        ]

    生成 `using HeadersInit = V8UnionRequestOrUSVString;` 并把别名登记到
    interface_name_map.json, 因此其它位置可直接写 "HeadersInit"。
    """

    _DEF = {
        "namespace": "dweb",
        "interface": {"name": "DeclaredUnionUser",
                      "class_name": "DeclaredUnionUser", "parent": None,
                      "Exposed": ["Window"]},
        "unions": [
            {"name": "HeadersInit", "members": ["Request", "USVString"]},
            {"name": "TestInit",
             "members": ["ResultOptional", "ParamsOptional"]},
            {"name": "MaybeHeaders", "members": ["Request", "USVString"],
             "nullable": True},
            {"name": "TestHeadersInit",
             "type": "(ResultOptional or ParamsOptional or Request)"},
            # 非联合声明(只有一个成员): 忽略
            {"name": "NotAUnion", "members": ["Request"]},
        ],
        "dictionaries": [{
            "name": "HeaderBag",
            "fields": [
                {"name": "headers", "type": "HeadersInit"},
                {"name": "label", "type": "string"},
            ],
        }],
        "attributes": [
            {"name": "maybe", "return": "MaybeHeaders"},
        ],
        "operations": [
            {"name": "testUnionType", "args": ["TestInit"],
             "return": "HeadersInit"},
        ],
    }

    def setUp(self):
        super().setUp()
        # main() 在解析出定义后会把 unions 段登记进映射(见
        # register_union_declarations); 直接调用生成函数时同样需要。
        register_union_declarations(self._DEF)

    def test_declaration_parsing(self):
        declarations = self._DEF["unions"]
        expected = [
            ("HeadersInit", "V8UnionRequestOrUSVString", False),
            ("TestInit", "V8UnionResultOptionalOrParamsOptional", False),
            ("MaybeHeaders", "V8UnionRequestOrUSVStringOrNull", True),
            ("TestHeadersInit",
             "V8UnionResultOptionalOrParamsOptionalOrRequest", False),
        ]
        for declaration, (name, class_name, nullable) in zip(declarations,
                                                             expected):
            union_type = parse_union_declaration(declaration)
            self.assertIsNotNone(union_type, name)
            self.assertEqual(union_declaration_name(declaration), name)
            self.assertEqual(UnionClassName(union_type), class_name)
            self.assertEqual(union_type.nullable, nullable)
        # 成员不足两个 / 不是联合类型: 返回 None
        self.assertIsNone(parse_union_declaration({"name": "X",
                                                   "members": ["Request"]}))
        self.assertIsNone(parse_union_declaration(
            {"name": "X", "type": "Request"}))
        self.assertIsNone(parse_union_declaration("Request"))
        self.assertEqual(union_declaration_name({"members": ["A", "B"]}), "")

    def test_declared_unions_are_collected(self):
        defn = InterfaceDef(self._DEF)
        self.assertEqual([UnionClassName(t) for t in collect_union_types(defn)],
                         ["V8UnionRequestOrUSVString",
                          "V8UnionResultOptionalOrParamsOptional",
                          "V8UnionRequestOrUSVStringOrNull",
                          "V8UnionResultOptionalOrParamsOptionalOrRequest"])
        self.assertEqual(union_declared_aliases(self._DEF),
                         {"V8UnionRequestOrUSVString": ["HeadersInit"],
                          "V8UnionResultOptionalOrParamsOptional": ["TestInit"],
                          "V8UnionRequestOrUSVStringOrNull": ["MaybeHeaders"],
                          "V8UnionResultOptionalOrParamsOptionalOrRequest":
                              ["TestHeadersInit"]})

    def test_alias_is_emitted_and_usable_as_type(self):
        defn = InterfaceDef(self._DEF)
        aliases = union_declared_aliases(self._DEF)
        head = generate_union_header(
            UnionDef(parse_union_declaration(self._DEF["unions"][0]),
                     aliases["V8UnionRequestOrUSVString"]), "dweb")
        self.assertIn("using HeadersInit = V8UnionRequestOrUSVString;", head)
        # 别名当类型名: 依赖头/参数检查/参数转换都用别名
        self.assertIn("HeadersInit", defn.dependencies)
        source = generate_v8_bindings_source(defn)
        self.assertIn('#include "v8_union_request_usvstring.h"', source)
        self.assertIn('#include "v8_union_resultoptional_paramsoptional.h"',
                      source)
        self.assertIn("embd::ArgItem<TestInit>", source)
        self.assertIn("embd::V8GetArgValue<TestInit>(info, info[0])", source)

    def test_nullable_declaration(self):
        union_def = UnionDef(
            parse_union_declaration(self._DEF["unions"][2]), ["MaybeHeaders"])
        header = generate_union_header(union_def, "dweb")
        self.assertIn("using MaybeHeaders = V8UnionRequestOrUSVStringOrNull;",
                      header)
        self.assertIn("kNull", header)

    def test_dictionary_field_of_declared_alias(self):
        defn = InterfaceDef(self._DEF)
        dictionary = self._DEF["dictionaries"][0]
        header = generate_dictionary_header(defn, dictionary)
        source = generate_dictionary_source(defn, dictionary)
        # 声明别名指向生成类 V8UnionRequestOrUSVString: 前置声明它
        self.assertIn("class V8UnionRequestOrUSVString;", header)
        self.assertNotIn("class HeadersInit;", header)
        self.assertIn("cppgc::Member<V8UnionRequestOrUSVString> headers;",
                      header)
        self.assertIn('#include "v8_union_request_usvstring.h"', source)

    def test_main_writes_alias_and_name_map_entry(self):
        root = Path(tempfile.mkdtemp(prefix='json_union_decl_'))
        (root / 'declared_union_user.json').write_text(
            json.dumps(self._DEF, indent=2), encoding='utf-8')
        out_dir = root / 'out'
        main_for(root, out_dir, ['--gen-info-file'])
        main_for(root, out_dir,
                 ['--input', str(root / 'declared_union_user.json')])
        header = (out_dir / 'v8_union_request_usvstring.h').read_text(
            encoding='utf-8')
        self.assertIn("using HeadersInit = V8UnionRequestOrUSVString;", header)
        self.assertTrue((out_dir / 'v8_union_request_usvstring.cpp').is_file())
        self.assertTrue(
            (out_dir / 'v8_union_resultoptional_paramsoptional_request.h')
            .is_file())
        name_map = json.loads((out_dir / 'interface_name_map.json').read_text(
            encoding='utf-8'))
        # 别名以名字为键(不是 anonymous); 同一个 union 不再额外登记匿名条目
        self.assertEqual(name_map['HeadersInit'], {
            'type': 'v8_union',
            'file_name': 'v8_union_request_usvstring',
            'class_name': 'V8UnionRequestOrUSVString',
            'iface_name': 'HeadersInit',
        })
        self.assertNotIn('V8UnionRequestOrUSVString', name_map)
        self.assertEqual(name_map['MaybeHeaders']['class_name'],
                         'V8UnionRequestOrUSVStringOrNull')
        # 字典/接口生成物里用别名与 union 依赖头
        dictionary_header = (out_dir / 'v8_header_bag.h').read_text(
            encoding='utf-8')
        self.assertIn("cppgc::Member<V8UnionRequestOrUSVString> headers;",
                      dictionary_header)
        binding = (out_dir / 'v8_declared_union_user.cpp').read_text(
            encoding='utf-8')
        self.assertIn("embd::ArgItem<TestInit>", binding)


def main_for(root: Path, out_dir: Path, extra: list) -> int:
    """调用 json 生成器的 main()(main() 直接读 sys.argv)。"""
    saved = sys.argv
    sys.argv = ['gen_cpp_binding.py', '--root-dir', str(root),
                '--output-dir', str(out_dir)] + extra
    try:
        main()
    finally:
        sys.argv = saved
    return 0


class CrossToolchainUnionTest(unittest.TestCase):
    """同一条 union: json 与 idl 两条工具链生成逐字节相同的 .h/.cpp。"""

    _IDL_FILES = {
        'request.webidl': '[Exposed=Window] interface Request {\n'
                          '  readonly attribute DOMString url;\n};\n',
        'event.webidl': '[Exposed=Window] interface Event {\n'
                        '  readonly attribute DOMString type;\n};\n',
        'result_optional.webidl': 'dictionary ResultOptional {\n'
                                  '  DOMString url;\n  DOMString path;\n};\n',
        'params_optional.webidl': 'dictionary ParamsOptional {\n'
                                  '  unsigned long value = 0;\n};\n',
        # typedef 命名的 union(与 json 的 unions 段对应)
        'union_api.webidl': 'typedef (ResultOptional or ParamsOptional) TestInit;\n'
                            '[Exposed=Window] interface UnionApi {\n'
                            '  attribute (Request or ResultOptional) option;\n'
                            '  void testUnion((Request or ResultOptional) value);\n'
                            '  (Request or ResultOptional) getOption();\n'
                            '  void testPair((ResultOptional or ParamsOptional) value);\n'
                            '  void testUnionType(TestInit value);\n'
                            '  void testMaybe(optional (Request or USVString)? value);\n'
                            '  void testMany(sequence<(Request or Event)> values);\n'
                            '  (Request or USVString) pick();\n'
                            '};\n',
    }
    _JSON_FILES = {
        'request.json': '{"namespace": "dweb", "interface": {"name": "Request", '
                        '"Exposed": ["Window"], "class_name": "Request", "parent": null}, '
                        '"attributes": [{"name": "url", "readonly": true, '
                        '"return": "string"}]}',
        'event.json': '{"namespace": "dweb", "interface": {"name": "Event", '
                      '"Exposed": ["Window"], "class_name": "Event", "parent": null}, '
                      '"attributes": [{"name": "type", "readonly": true, '
                      '"return": "string"}]}',
        'result_optional.json': '{"namespace": "dweb", "interface": '
                                '{"name": "ResultOptionalOwner", '
                                '"class_name": "ResultOptionalOwner", "parent": null}, '
                                '"dictionaries": [{"name": "ResultOptional", "fields": ['
                                '{"name": "url", "type": "string"}, '
                                '{"name": "path", "type": "string"}]}]}',
        'params_optional.json': '{"namespace": "dweb", "interface": '
                                '{"name": "ParamsOptionalOwner", '
                                '"class_name": "ParamsOptionalOwner", "parent": null}, '
                                '"dictionaries": [{"name": "ParamsOptional", "fields": ['
                                '{"name": "value", "type": "uint32", '
                                '"default_value": 0}]}]}',
        'union_api.json': '{"namespace": "dweb", "interface": {"name": "UnionApi", '
                          '"Exposed": ["Window"], "class_name": "UnionApi", '
                          '"parent": null}, '
                          '"unions": [{"name": "TestInit", '
                          '"members": ["ResultOptional", "ParamsOptional"]}], '
                          '"attributes": [{"name": "option", '
                          '"return": "(Request or ResultOptional)"}], "operations": ['
                          '{"name": "testUnion", '
                          '"args": ["(Request or ResultOptional)"], "return": null}, '
                          '{"name": "getOption", "args": [], '
                          '"return": "(Request or ResultOptional)"}, '
                          '{"name": "testPair", '
                          '"args": ["(ResultOptional or ParamsOptional)"], '
                          '"return": null}, '
                          '{"name": "testUnionType", "args": ["TestInit"], '
                          '"return": null}, '
                          '{"name": "testMaybe", '
                          '"args": ["optional (Request or USVString)?"], "return": null}, '
                          '{"name": "testMany", "args": ["array<(Request or Event)>"], '
                          '"return": null}, '
                          '{"name": "pick", "args": [], '
                          '"return": "(Request or USVString)"}]}',
    }

    def _run_generator(self, script: str, root: Path, out_dir: Path,
                       input_name: str, extra: list):
        for args in (['--root-dir', str(root), '--gen-info-file',
                      '--output-dir', str(out_dir)],
                     ['--input', str(root / input_name), '--root-dir', str(root),
                      '--output-dir', str(out_dir)] + extra):
            result = subprocess.run([sys.executable, script] + args,
                                    capture_output=True, text=True)
            self.assertEqual(result.returncode, 0,
                             '%s failed: %s' % (script, result.stderr[-800:]))

    def _union_file_names(self, out_dir: Path) -> list:
        """按 name map 取联合类型生成的文件名(避免与接口桥接头混淆)。"""
        data = json.loads((out_dir / 'interface_name_map.json').read_text(
            encoding='utf-8'))
        names = set()
        for info in data.values():
            if isinstance(info, dict) and info.get('type') == 'v8_union':
                names.add(info['file_name'] + '.h')
                names.add(info['file_name'] + '.cpp')
        return sorted(names)

    def test_generated_union_files_are_byte_identical(self):
        idl_dir = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                               '..', 'idl_gen_cpp')
        idl_script = os.path.join(idl_dir, 'gen_cpp_binding.py')
        json_script = os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                   'gen_cpp_binding.py')
        base = Path(tempfile.mkdtemp(prefix='json_union_cross_'))
        idl_root, json_root = base / 'idl', base / 'json'
        idl_out, json_out = base / 'idl_out', base / 'json_out'
        for root, files in ((idl_root, self._IDL_FILES),
                            (json_root, self._JSON_FILES)):
            root.mkdir()
            for name, text in files.items():
                (root / name).write_text(text, encoding='utf-8')

        self._run_generator(idl_script, idl_root, idl_out, 'union_api.webidl',
                            ['--namespace', 'dweb'])
        self._run_generator(json_script, json_root, json_out, 'union_api.json',
                            [])

        idl_names = self._union_file_names(idl_out)
        json_names = self._union_file_names(json_out)
        self.assertEqual(json_names, idl_names)
        # 覆盖了: 接口+字典 / 两个字典 / 可空 / 序列元素 / 字符串成员
        self.assertIn('v8_union_request_resultoptional.h', idl_names)
        self.assertIn('v8_union_resultoptional_paramsoptional.h', idl_names)
        self.assertIn('v8_union_request_usvstring_null.h', idl_names)
        self.assertIn('v8_union_request_event.h', idl_names)
        for name in idl_names:
            idl_text = (idl_out / name).read_text(encoding='utf-8')
            json_text = (json_out / name).read_text(encoding='utf-8')
            self.assertEqual(
                json_text, idl_text,
                '%s differs between json_gen_cpp and idl_gen_cpp' % name)
        # 命名联合类型(json 的 unions 段 / idl 的 union typedef)也逐字节一致:
        # 两侧都生成 `using TestInit = V8UnionResultOptionalOrParamsOptional;`
        alias_header = (idl_out / 'v8_union_resultoptional_paramsoptional.h') \
            .read_text(encoding='utf-8')
        self.assertIn("using TestInit = V8UnionResultOptionalOrParamsOptional;",
                      alias_header)
        self.assertEqual(
            (json_out / 'v8_union_resultoptional_paramsoptional.h')
            .read_text(encoding='utf-8'), alias_header)


if __name__ == '__main__':
    unittest.main(verbosity=2)
