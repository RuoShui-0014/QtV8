# -*- coding: utf-8 -*-
"""json_gen_cpp 类型解析(type_map.py / IDLType)单元测试。

覆盖:
  - IDLType 对象化解析: kind/name/inner/optional/nullable 等信息, 其中 "?" 后缀
    表示可能为 null(与 idl 工具链的 TypeNode.nullable 一致), 如 "string?" 表示
    string 类型且可能为 null;
  - 兼容的字符串 API(is_*_type / get_*_type / get_absolute_idl_type /
    get_type_cpp / get_define_cpp_type)在原有输入上的行为不变, 并支持 "?";
  - 端到端: 含可空类型的接口定义经 gen_cpp_binding / gen_cpp_source 生成代码。

运行(在 src/tools/json_gen_cpp/ 目录下):
    python -m unittest type_map_test -v
"""

import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

from type_map import (IDLType, IdlCppMap,
                      get_absolute_idl_type, get_type_cpp, get_define_cpp_type,
                      is_base_idl_type, is_base_cpp_type, get_cpp_type_by_idl,
                      is_optional_type, get_optional_type,
                      is_function_type, get_function_type,
                      is_array_type, get_array_type,
                      is_promise_type, get_promise_type)


class IDLTypeParseTest(unittest.TestCase):
    """IDLType 对象携带的信息: 类型名 / 种类 / 可空 / 可选 / 元素类型。"""

    def test_base_types(self):
        t = IDLType("string")
        self.assertEqual(t.kind, "base")
        self.assertEqual(t.name, "string")
        self.assertEqual(t.idl, "string")
        self.assertFalse(t.nullable)
        self.assertFalse(t.optional)
        self.assertFalse(t.variadic)
        self.assertIsNone(t.inner)
        # 多词基础类型
        self.assertEqual(IDLType("unsigned long long").kind, "base")
        self.assertEqual(IDLType("unsigned long long").name, "unsigned long long")
        self.assertEqual(IDLType("long long").name, "long long")
        # 全部映射表条目都是基础类型(变参 "..." 单独归类为 variadic)
        for idl in IdlCppMap:
            if idl == "...":
                self.assertEqual(IDLType(idl).kind, "variadic", idl)
            else:
                self.assertEqual(IDLType(idl).kind, "base", idl)

    def test_nullable(self):
        # "string?" —— string 类型且可能为 null(同 idl 的 '?' 语义)
        t = IDLType("string?")
        self.assertEqual(t.kind, "base")
        self.assertEqual(t.name, "string")
        self.assertTrue(t.nullable)
        self.assertFalse(t.optional)
        # "?" 不改变 C++ 类型(与 idl 工具链一致)
        self.assertEqual(t.cpp_type(), "embd::String")
        self.assertEqual(get_type_cpp("string?"), "embd::String")
        self.assertEqual(get_absolute_idl_type("string?"), "string")
        # 多词基础类型 + 可空
        t2 = IDLType("unsigned long long?")
        self.assertEqual(t2.name, "unsigned long long")
        self.assertTrue(t2.nullable)
        self.assertEqual(t2.cpp_type(), "uint64_t")
        # 自定义(接口/字典)类型 + 可空: 本身是指针, 类型不变
        t3 = IDLType("Foo?")
        self.assertEqual(t3.kind, "typeref")
        self.assertEqual(t3.name, "Foo")
        self.assertTrue(t3.nullable)
        self.assertEqual(t3.absolute_name(), "Foo")
        self.assertEqual(get_type_cpp("Foo?"), "Foo")
        self.assertEqual(get_define_cpp_type("Foo?"), "Foo*")
        # 复合类型 + 可空
        t4 = IDLType("array<Foo>?")
        self.assertEqual(t4.kind, "array")
        self.assertTrue(t4.nullable)
        self.assertEqual(t4.inner.kind, "typeref")
        self.assertEqual(get_type_cpp("array<Foo>?"), "std::vector<Foo*>")

    def test_optional(self):
        t = IDLType("optional string")
        self.assertTrue(t.optional)
        self.assertFalse(t.nullable)
        self.assertEqual(t.name, "string")
        # 可选 + 可空可以组合
        t2 = IDLType("optional string?")
        self.assertTrue(t2.optional)
        self.assertTrue(t2.nullable)
        self.assertEqual(t2.name, "string")
        t3 = IDLType("optional Foo?")
        self.assertTrue(t3.optional)
        self.assertTrue(t3.nullable)
        self.assertEqual(t3.kind, "typeref")
        # optional 前缀在空格等细节上的宽容处理
        self.assertTrue(IDLType("optional  string").optional)
        self.assertTrue(IDLType("optional  string").nullable is False)
        self.assertEqual(IDLType("optional  string").name, "string")

    def test_variadic(self):
        t = IDLType("...")
        self.assertTrue(t.variadic)
        self.assertEqual(t.kind, "variadic")
        self.assertTrue(t.optional)  # 与旧 is_optional_type("...") 语义一致
        self.assertFalse(t.nullable)
        self.assertEqual(t.name, "...")
        self.assertEqual(get_type_cpp("..."), "std::vector<embd::ScriptValue>")
        self.assertEqual(get_define_cpp_type("...", is_arg=True),
                         "const std::vector<embd::ScriptValue>&")
        self.assertEqual(get_define_cpp_type("...", is_arg=False),
                         "std::vector<embd::ScriptValue>")
        self.assertEqual(get_absolute_idl_type("..."), "...")
        # 'optional ...' 属异常写法, 但按旧行为解析为变参
        t2 = IDLType("optional ...")
        self.assertTrue(t2.variadic)
        self.assertTrue(t2.optional)

    def test_compound_types(self):
        # array<T>: name 为关键字, inner 为元素类型对象
        t = IDLType("array<int32>")
        self.assertEqual(t.kind, "array")
        self.assertEqual(t.name, "array")
        self.assertEqual(t.inner.kind, "base")
        self.assertEqual(t.inner.name, "int32")
        self.assertEqual(t.absolute_name(), "int32")
        self.assertEqual(get_type_cpp("array<int32>"), "std::vector<int32_t>")
        # 元素为基础类型(按值)与自定义类型(指针)的区别
        self.assertEqual(get_type_cpp("array<string>"), "std::vector<embd::String>")
        self.assertEqual(get_type_cpp("array<Foo>"), "std::vector<Foo*>")
        # 元素可空
        t2 = IDLType("array<string?>")
        self.assertTrue(t2.inner.nullable)
        self.assertEqual(t2.inner.name, "string")
        # 嵌套
        t3 = IDLType("array<array<int32>>")
        self.assertEqual(t3.kind, "array")
        self.assertEqual(t3.inner.kind, "array")
        self.assertEqual(t3.inner.inner.name, "int32")
        self.assertEqual(t3.absolute_name(), "int32")
        # promise<T>
        t4 = IDLType("promise<Event>?")
        self.assertEqual(t4.kind, "promise")
        self.assertTrue(t4.nullable)
        self.assertEqual(t4.inner.kind, "typeref")
        self.assertEqual(get_absolute_idl_type("promise<Event>?"), "Event")
        self.assertEqual(get_type_cpp("promise<Event>"),
                         "embd::ScriptPromise<Event>")
        # function<T> —— 回调
        t5 = IDLType("function<OnCallback>")
        self.assertEqual(t5.kind, "function")
        self.assertEqual(t5.inner.kind, "typeref")
        self.assertEqual(get_absolute_idl_type("function<OnCallback>"), "OnCallback")

    def test_absolute_name(self):
        cases = {
            "string": "string",
            "string?": "string",
            "Foo?": "Foo",
            "optional Foo": "Foo",
            "optional array<Foo>?": "Foo",
            "promise<any>": "any",
            "promise<Event>?": "Event",
            "array<ParamsOptional>": "ParamsOptional",
            "array<array<int32>>": "int32",
            "function<OnCallback>": "OnCallback",
            "...": "...",
            "unsigned long long?": "unsigned long long",
        }
        for raw, expected in cases.items():
            self.assertEqual(get_absolute_idl_type(raw), expected, raw)
            self.assertEqual(IDLType(raw).absolute_name(), expected, raw)

    def test_defined_cpp_types(self):
        """C++ 映射(值类型与骨架声明类型), '?' 不改变 C++ 类型。"""
        cpp_cases = {
            "string": "embd::String",
            "string?": "embd::String",
            "unsigned long long?": "uint64_t",
            "Foo": "Foo",
            "Foo?": "Foo",
            "array<Foo>": "std::vector<Foo*>",
            "array<Foo>?": "std::vector<Foo*>",
            "array<string?>": "std::vector<embd::String>",
            "promise<Event>": "embd::ScriptPromise<Event>",
            "optional Foo?": "Foo",
        }
        for raw, expected in cpp_cases.items():
            self.assertEqual(get_type_cpp(raw), expected, raw)
            self.assertEqual(IDLType(raw).cpp_type(), expected, raw)
        define_cases = {
            # (idl, is_arg) -> C++ 类型
            ("string", True): "const embd::String&",
            ("string", False): "embd::String",
            ("string?", True): "const embd::String&",
            ("string?", False): "embd::String",
            ("Foo", True): "Foo*",
            ("Foo?", True): "Foo*",
            ("Foo?", False): "Foo*",
            ("array<Foo>", True): "const std::vector<Foo*>&",
            ("array<Foo>", False): "std::vector<Foo*>",
            ("array<string>?", True): "const std::vector<embd::String>&",
            ("promise<Event>", False): "embd::ScriptPromise<Event>",
            ("function<OnCallback>", True): "OnCallback*",
            ("...", True): "const std::vector<embd::ScriptValue>&",
            ("...", False): "std::vector<embd::ScriptValue>",
            ("optional uint32", True): "uint32_t",
        }
        for (raw, is_arg), expected in define_cases.items():
            self.assertEqual(get_define_cpp_type(raw, is_arg), expected, (raw, is_arg))
            self.assertEqual(IDLType(raw).define_cpp_type(is_arg), expected, (raw, is_arg))

    def test_nullable_boundary_helpers(self):
        """C++ 边界可空判定: string? 与接口/字典 Foo? 可表达 null,
        数值/复合类型没有 null 表示, '?' 在边界不生效。"""
        from type_map import is_nullable_arg_type, is_nullable_string_type
        self.assertTrue(is_nullable_string_type("string?"))
        self.assertTrue(is_nullable_string_type("optional string?"))
        self.assertFalse(is_nullable_string_type("string"))
        self.assertFalse(is_nullable_string_type("Foo?"))     # 指针类型, 无需标记
        self.assertFalse(is_nullable_string_type("array<Foo>?"))
        self.assertFalse(is_nullable_string_type(""))
        self.assertTrue(is_nullable_arg_type("string?"))
        self.assertTrue(is_nullable_arg_type("Foo?"))
        self.assertTrue(is_nullable_arg_type("optional Foo?"))
        self.assertFalse(is_nullable_arg_type("uint32?"))     # 数值不能为 null
        self.assertFalse(is_nullable_arg_type("string"))
        self.assertFalse(is_nullable_arg_type("array<Foo>?"))
        self.assertFalse(is_nullable_arg_type("..."))
        self.assertFalse(is_nullable_arg_type(None))

    def test_lenient_parse_of_junk(self):
        """异常写法不抛异常(工具链保持宽容)。"""
        for junk in ("", "?", "optional", "optional ?", "<Foo>", "array<>",
                     "array<Foo>bar", "array<?>"):
            t = IDLType(junk)
            self.assertTrue(t.kind in ("base", "typeref", "array", "promise",
                                       "function", "variadic"), junk)
            self.assertIsInstance(t.name, str)


class LegacyHelperCompatTest(unittest.TestCase):
    """旧的字符串辅助 API 在既有输入上保持原行为(回归保护)。"""

    def test_is_base_idl_type(self):
        self.assertTrue(is_base_idl_type("string"))
        self.assertTrue(is_base_idl_type("unsigned long long"))
        self.assertTrue(is_base_idl_type("..."))   # '...' 在映射表内, 视为已认知类型
        self.assertFalse(is_base_idl_type("Foo"))
        self.assertFalse(is_base_idl_type("array<Foo>"))
        self.assertFalse(is_base_idl_type("string?"))
        self.assertFalse(is_base_idl_type(""))
        self.assertFalse(is_base_idl_type(None))

    def test_optional_helpers(self):
        self.assertTrue(is_optional_type("optional string"))
        self.assertTrue(is_optional_type("optional unsigned long long"))
        self.assertTrue(is_optional_type("..."))
        self.assertFalse(is_optional_type("string"))
        self.assertFalse(is_optional_type(None))
        self.assertEqual(get_optional_type("optional string"), "string")
        self.assertEqual(get_optional_type("optional unsigned long long"),
                         "unsigned long long")
        self.assertEqual(get_optional_type("..."), "...")
        # 可空标记留在剥除 optional 后的文本上, 由解析层继续处理
        self.assertEqual(get_optional_type("optional Foo?"), "Foo?")

    def test_compound_helpers(self):
        self.assertTrue(is_array_type("array<Foo>"))
        self.assertFalse(is_array_type("promise<Foo>"))
        self.assertTrue(is_promise_type("promise<Event>"))
        self.assertFalse(is_function_type("promise<Event>"))
        self.assertTrue(is_function_type("function<OnCallback>"))
        # '?' 后缀不影响复合类型判定(对象化解析后的新能力)
        self.assertTrue(is_array_type("array<Foo>?"))
        self.assertTrue(is_promise_type("promise<Event>?"))
        self.assertEqual(get_array_type("array<Foo>"), "Foo")
        self.assertEqual(get_array_type("array<string?>"), "string?")
        self.assertEqual(get_promise_type("promise<Event>?"), "Event")
        self.assertEqual(get_function_type("function<OnCallback>"), "OnCallback")
        self.assertEqual(get_array_type("string"), "")
        self.assertEqual(get_promise_type(None), "")
        self.assertFalse(is_array_type(""))
        self.assertFalse(is_function_type(None))

    def test_legacy_output_table(self):
        """既有类型字符串上, 各 API 输出与旧实现逐一一致。"""
        # (输入, is_base, is_optional, absolute, cpp, define_arg, define_ret)
        table = [
            ("string", True, False, "string", "embd::String",
             "const embd::String&", "embd::String"),
            ("boolean", True, False, "boolean", "bool", "bool", "bool"),
            ("any", True, False, "any", "embd::ScriptValue",
             "embd::ScriptValue", "embd::ScriptValue"),
            ("object", True, False, "object", "embd::ScriptObject",
             "embd::ScriptObject", "embd::ScriptObject"),
            ("null", True, False, "null", "std::nullptr_t",
             "std::nullptr_t", "std::nullptr_t"),
            ("undefined", True, False, "undefined", "embd::JSUndefined",
             "embd::JSUndefined", "embd::JSUndefined"),
            ("...", True, True, "...", "std::vector<embd::ScriptValue>",
             "const std::vector<embd::ScriptValue>&",
             "std::vector<embd::ScriptValue>"),
            ("unsigned short", True, False, "unsigned short", "uint16_t",
             "uint16_t", "uint16_t"),
            ("long long", True, False, "long long", "int64_t", "int64_t", "int64_t"),
            ("unsigned long long", True, False, "unsigned long long", "uint64_t",
             "uint64_t", "uint64_t"),
            ("optional string", False, True, "string", "embd::String",
             "const embd::String&", "embd::String"),
            ("optional uint32", False, True, "uint32", "uint32_t",
             "uint32_t", "uint32_t"),
            ("optional unsigned long long", False, True, "unsigned long long",
             "uint64_t", "uint64_t", "uint64_t"),
            ("optional any", False, True, "any", "embd::ScriptValue",
             "embd::ScriptValue", "embd::ScriptValue"),
            ("optional Foo", False, True, "Foo", "Foo", "Foo*", "Foo*"),
            ("optional ...", False, True, "...", "std::vector<embd::ScriptValue>",
             "const std::vector<embd::ScriptValue>&",
             "std::vector<embd::ScriptValue>"),
            ("Foo", False, False, "Foo", "Foo", "Foo*", "Foo*"),
            ("Event", False, False, "Event", "Event", "Event*", "Event*"),
            ("ParamsOptional", False, False, "ParamsOptional", "ParamsOptional",
             "ParamsOptional*", "ParamsOptional*"),
            ("array<Foo>", False, False, "Foo", "std::vector<Foo*>",
             "const std::vector<Foo*>&", "std::vector<Foo*>"),
            ("array<string>", False, False, "string", "std::vector<embd::String>",
             "const std::vector<embd::String>&", "std::vector<embd::String>"),
            ("array<ParamsOptional>", False, False, "ParamsOptional",
             "std::vector<ParamsOptional*>", "const std::vector<ParamsOptional*>&",
             "std::vector<ParamsOptional*>"),
            ("array<any>", False, False, "any", "std::vector<embd::ScriptValue>",
             "const std::vector<embd::ScriptValue>&",
             "std::vector<embd::ScriptValue>"),
            ("promise<Event>", False, False, "Event", "embd::ScriptPromise<Event>",
             "embd::ScriptPromise<Event>", "embd::ScriptPromise<Event>"),
            ("promise<any>", False, False, "any", "embd::ScriptPromise<any>",
             "embd::ScriptPromise<embd::ScriptValue>",
             "embd::ScriptPromise<embd::ScriptValue>"),
            ("promise<string>", False, False, "string", "embd::ScriptPromise<string>",
             "embd::ScriptPromise<embd::String>",
             "embd::ScriptPromise<embd::String>"),
            ("function<OnCallback>", False, False, "OnCallback", "OnCallback",
             "OnCallback*", "OnCallback*"),
            ("optional array<Foo>", False, True, "Foo", "std::vector<Foo*>",
             "const std::vector<Foo*>&", "std::vector<Foo*>"),
            ("optional promise<Event>", False, True, "Event",
             "embd::ScriptPromise<Event>", "embd::ScriptPromise<Event>",
             "embd::ScriptPromise<Event>"),
            ("", False, False, "undefined", "embd::JSUndefined",
             "embd::JSUndefined", "embd::JSUndefined"),
            # 新能力: 可空 '?' 只携带信息, C++ 映射与不带 '?' 时一致
            # (is_base 按原字符串判断(旧语义), 故 "string?" 为 False;
            #  绝对类型名剥离 '?' 后为 "string")
            ("string?", False, False, "string", "embd::String",
             "const embd::String&", "embd::String"),
            ("Foo?", False, False, "Foo", "Foo", "Foo*", "Foo*"),
            ("array<Foo>?", False, False, "Foo", "std::vector<Foo*>",
             "const std::vector<Foo*>&", "std::vector<Foo*>"),
            ("promise<Event>?", False, False, "Event", "embd::ScriptPromise<Event>",
             "embd::ScriptPromise<Event>", "embd::ScriptPromise<Event>"),
        ]
        for (raw, is_base, is_optional, absolute, cpp, def_arg, def_ret) in table:
            self.assertEqual(is_base_idl_type(raw), is_base, raw)
            self.assertEqual(is_optional_type(raw), is_optional, raw)
            self.assertEqual(get_absolute_idl_type(raw), absolute, raw)
            self.assertEqual(get_type_cpp(raw), cpp, raw)
            self.assertEqual(get_define_cpp_type(raw, True), def_arg, raw)
            self.assertEqual(get_define_cpp_type(raw, False), def_ret, raw)


def _make_nullable_demo_interface() -> dict:
    """含可空类型的接口定义(与 README 的结构一致)。"""
    return {
        "namespace": "dweb",
        "interface": {"name": "NullableDemo", "parent": None},
        "constructor": {
            "args": ["string?", "optional Foo?"],
            "ExceptionState": True,
        },
        "dictionaries": [{
            "name": "NullableBag",
            "fields": [
                {"name": "note", "type": "string?"},
                {"name": "item", "type": "Foo?"},
                {"name": "items", "type": "array<Foo>?"},
            ],
        }],
        "attributes": [
            {"name": "label", "readonly": True, "return": "string?"},
            {"name": "maybeFoo", "return": "Foo?"},
            {"name": "plain", "readonly": True, "return": "string"},
        ],
        "operations": [
            {"name": "pick", "args": ["Foo?", "optional string?"],
             "return": "string?"},
            # 反例: 数值/布尔没有 null 表示, '?' 不改变其参数检查与返回设置
            {"name": "count", "args": ["optional uint32?"],
             "return": "boolean"},
            # 规格: string 正常返回 / string? 以 kNullable 设置(见下方断言)
            {"name": "echo", "args": [], "return": "string"},
        ],
    }


class NullableEndToEndTest(unittest.TestCase):
    """可空('?')类型定义端到端生成: 不抛异常、'?' 不泄漏进 C++ 代码。"""

    def _binding_artifacts(self):
        import gen_cpp_binding as binding
        data = _make_nullable_demo_interface()
        defn = binding.InterfaceDef(data)
        self.assertIn("Foo", defn.dependencies)  # '?' 不影响依赖收集
        header = binding.generate_v8_bindings_header(defn)
        source = binding.generate_v8_bindings_source(defn)
        dictionary = data["dictionaries"][0]
        dictionary_header = binding.generate_dictionary_header(defn, dictionary)
        dictionary_source = binding.generate_dictionary_source(defn, dictionary)
        return defn, header, source, dictionary_header, dictionary_source

    def _skeleton_artifacts(self):
        import gen_cpp_source as skeleton
        data = _make_nullable_demo_interface()
        defn = skeleton.InterfaceDef(data)
        header = skeleton.generate_cpp_header(defn)
        source = skeleton.generate_cpp_source(defn)
        return header, source

    def test_dictionary_nullable_fields(self):
        _, _, _, dictionary_header, dictionary_source = self._binding_artifacts()
        # 字段 C++ 类型与不带 '?' 一致: string? -> embd::String, Foo? -> Member<Foo>
        self.assertIn("embd::String note", dictionary_header)
        self.assertIn("cppgc::Member<Foo> item", dictionary_header)
        self.assertIn("std::vector<Foo*> items", dictionary_header)
        self.assertIn("class Foo;", dictionary_header)     # 前置声明取自绝对类型名
        self.assertIn('#include "foo.h"', dictionary_source)
        self.assertIn("visitor->Trace(item);", dictionary_source)
        self.assertNotIn("visitor->Trace(items);", dictionary_source)
        for text in (dictionary_header, dictionary_source):
            self.assertNotIn("Foo?", text)
            self.assertNotIn("string?", text)

    def test_skeleton_nullable_signatures(self):
        header, _ = self._skeleton_artifacts()
        self.assertIn("embd::String GetLabel();", header)       # string? -> 值类型
        self.assertIn("Foo* GetMaybeFoo();", header)            # Foo? -> 指针
        self.assertIn("const embd::String& arg_0", header)      # ctor string?
        self.assertIn("Foo* arg_1 = {}", header)                # ctor optional Foo?
        self.assertIn("embd::String Pick(Foo* arg_0, const embd::String& arg_1 = {})",
                      header)
        self.assertIn("void SetMaybeFoo(Foo* value);", header)
        self.assertNotIn("?", header)

    def test_binding_nullable_args(self):
        defn, header, source, _, _ = self._binding_artifacts()
        # 可空参数("string?"/"Foo?")放行 JS null: 检查项用 embd::NullableArgItem
        # (见 embedder/check_argument.h); C++ 转换类型与不带 '?' 时相同。
        self.assertIn("embd::CheckRequireArgs<embd::NullableArgItem<embd::String>>(info)",
                      source)  # ctor 必选 string?
        self.assertIn("embd::CheckOptionArg<1, embd::NullableArgItem<Foo>>(info)",
                      source)  # ctor 可选 Foo?
        self.assertIn("embd::V8GetArgValue<embd::String>(info, info[0])", source)
        # 属性 setter 值参数: Foo? -> NullableArgItem<Foo>
        self.assertIn("embd::CheckRequireArgs<embd::NullableArgItem<Foo>>(info)",
                      source)
        self.assertIn("embd::V8GetArgValue<Foo>(info, info[0])", source)
        # 方法 pick: 必选 Foo? / 可选 string?
        self.assertIn("embd::CheckOptionArg<1, embd::NullableArgItem<embd::String>>(info)",
                      source)
        # 数值等没有 null 表示: '?' 不改变检查(仍为严格 ArgItem, JS null 报类型错)
        self.assertIn("embd::CheckOptionArg<0, embd::ArgItem<uint32_t>>(info)",
                      source)
        self.assertNotIn("NullableArgItem<uint32_t>", source)
        for text in (header, source):
            self.assertNotIn("?", text)

    def test_binding_nullable_returns(self):
        _, _, source, _, _ = self._binding_artifacts()
        # 规格: 类型无 '?' 时正常返回; 'string?' 可能为空, 以 kNullable 设置:
        #   string  -> embd::V8SetReturnValue(info, result/return_value);
        #   string? -> embd::V8SetReturnValue(info, result/return_value,
        #                                      embd::V8ReturnValue::kNullable);
        self.assertIn("embd::V8SetReturnValue(info, return_value, "
                      "embd::V8ReturnValue::kNullable);", source)  # label getter
        self.assertIn("embd::V8SetReturnValue(info, return_value);", source)
        self.assertIn("embd::V8SetReturnValue(info, result, "
                      "embd::V8ReturnValue::kNullable);", source)  # pick 返回
        self.assertIn("embd::V8SetReturnValue(info, result);", source)
        # 对象类型本身是指针(nullptr -> JS null), 无需标记
        self.assertEqual(source.count("embd::V8ReturnValue::kNullable"), 3)


if __name__ == "__main__":
    unittest.main(verbosity=2)
