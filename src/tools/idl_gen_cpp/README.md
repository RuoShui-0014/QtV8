# V8 IDL 绑定工具 (idl_gen_cpp)

Web IDL → V8 桥接代码生成工具链（参照 Chromium 的 WebIDL → V8 binding 代码生成），
流水线：`.idl` → `idl_parser`（AST）→ `idl_ast`（类型化 py 类）→ C++ 生成器。

目录布局与 `json_gen_cpp/` 一一对应（`code_template` / `type_map` / `utils` /
`gen_cpp_source` / 生成入口）：

| 路径 | 作用 |
|---|---|
| `idl_parser/` | Web IDL 解析器（基于 PLY），输出通用 `IDLNode` AST（节点类型为字符串，如 `Interface`、`Type`） |
| `ply/` | 内置 PLY 词法/语法分析库 |
| `idl_ast.py` | **AST 转换器**：把 `idl_parser` 的 AST 完整转换为 **JSON 格式** 与 **py 类格式**（InterfaceDef 风格成员属性） |
| `code_template.py` | C++ 代码模板：复用 `json_gen_cpp/code_template.py`（importlib 加载，单一模板源）+ IDL 专属模板（枚举/typedef/重载分发） |
| `type_map.py` | Web IDL 类型 → C++ 类型映射 + 参数辅助（`TypeNode` 驱动，与 json 工具链映射保持一致） |
| `utils.py` | 共享辅助：命名转换、缩进、扩展属性查询、IDL 文件解析等 |
| `gen_cpp_source.py` | **骨架生成器**（对应 `json_gen_cpp/gen_cpp_source.py`）：接口/字典/枚举/typedef → `{name_lower}.h/.cpp` |
| `gen_v8_binding.py` | **V8 桥接生成器**（对应 `json_gen_cpp/gen_cpp_binding.py`）：接口 → `v8_{name_lower}.h/.cpp` |
| `gen_cpp_binding.py` | 组合入口：一次运行上述两个生成器 |
| `idl_ast_test.py` / `gen_cpp_binding_test.py` | 两个环节的测试 |
| `test.idl` | 简单示例接口定义 |
| `demo.idl` | 功能示例：枚举 / 多构造器 / 可选与变长参数 / Promise / sequence / 静态方法 |
| `test.idl.json` / `test_ast.py` | `test.idl` 的 JSON / py 类格式示例产物 |
| `samples/` | `test.idl` 生成的 C++ 产物示例（`test.h/.cpp`、`v8_test.h/.cpp`） |

## 生成 C++ 类

与 `json_gen_cpp/gen_cpp_binding.py`（V8 桥接）+ `gen_cpp_source.py`（接口骨架）
对应的 IDL 版本：解析 `.idl` 得到 py 类模型后，按定义生成 C++ 文件：

| 定义 | 生成文件 |
|---|---|
| `interface` | `{name_lower}.h/.cpp`（接口骨架类）+ `v8_{name_lower}.h/.cpp`（V8 桥接） |
| `dictionary` | `{name_lower}.h/.cpp`（`embd::DictionaryBase` 子类） |
| `enum` | `{name_lower}.h`（`enum class`） |
| `typedef` | `{name_lower}.h`（`using` 别名） |

```bash
# 组合入口：一次生成全部文件（默认命名空间 dweb）
python gen_cpp_binding.py test.idl --output-dir samples

# 单独生成骨架类（接口/字典/枚举/typedef）
python gen_cpp_source.py test.idl --output-dir samples

# 单独生成 V8 桥接（接口）
python gen_v8_binding.py test.idl --output-dir samples

# 目录输入（递归收集 *.idl）
python gen_cpp_binding.py src/core --output-dir build/gen/idl_bindings

# 预览（不写文件）
python gen_cpp_binding.py demo.idl --dry-run

# 参数：--namespace <ns>、--tag N、--max-subclass-tag N（V8 ≥ 13 的 CppHeapPointerTag）
```

生成内容（与 json 工具链同构）：

- **接口骨架**：`Create()`（每个 `constructor` 一个重载）、`static constexpr` 常量、
  `Get/Set` 属性访问器（`readonly` 只生成 getter）、成员方法（`static` 生成
  `StaticXxx`）；`[ScriptState]` / `[ExceptionState]` 扩展属性注入对应参数；
  可选参数生成 `= {}` 默认值；父类继承 `embd::ScriptWrappable`（或 IDL 父接口）。
- **V8 桥接**：构造函数/属性/操作回调、可选参数 `embd::CheckOptionArg`、变长参数
  `embd::V8GetVariadicArgValue`、同名操作与多构造器的按参数个数重载分发、
  `InstallInterfaceTemplate`（常量/属性/操作安装）、引用表 `GetRefTableOfV8{Name}`。
- **字典**：字段 + 默认值（`embd::String setString{"Foo"};`）、JS 对象 ↔ C++ 的
  `Create`/`FillTemplateProperties`/`FillValues`/`Trace`。
- 未生成（跳过并提示）：`namespace`、`callback`、`includes`、特殊操作
  （`getter/setter/deleter` 命名属性拦截）、typeref 常量、错误恢复节点。

### Web IDL 类型 → C++ 类型（type_map.py）

| Web IDL | C++ |
|---|---|
| `boolean` / `byte` / `octet` | `bool` / `int8_t` / `uint8_t` |
| `short` / `unsigned short` | `int16_t` / `uint16_t` |
| `long` / `unsigned long` | `int32_t` / `uint32_t` |
| `long long` / `unsigned long long` | `int64_t` / `uint64_t` |
| `float` / `double`（含 `unrestricted`） | `float` / `double` |
| `DOMString` / `ByteString` / `USVString` | `embd::String`（作参数为 `const embd::String&`） |
| `any` / `object` / `undefined` / `void` | `embd::ScriptValue` / `embd::ScriptObject` / `embd::JSUndefined` / `void` |
| `T`（其他接口/字典） | `T*`（前置声明） |
| `sequence<T>` / `FrozenArray<T>` | `std::vector<T>`（对象元素为 `T*`） |
| `Promise<T>` | `embd::ScriptPromise<T>` |
| `record<K, V>` | `std::vector<std::pair<embd::String, V>>` |
| 联合类型 / 可空 `?` | `embd::ScriptValue` / 保持原类型（对象类型本就是指针） |

## idl_ast.py：AST 的两种输出格式

`idl_parser` 的 AST 由通用 `IDLNode` 组成，节点种类只是一串字符串。`idl_ast.py`
将该树无损转换为两种可直接消费的格式：

1. **JSON 格式** —— 纯数据字典，`json.dumps` 即可落盘，`json_to_ast()` 可完整还原；
2. **py 类格式** —— 每个 AST 节点种类对应一个类（`FileNode`、`InterfaceNode`、
   `AttributeNode`、`TypeNode` ……），采用与 `json_gen_cpp/gen_cpp_binding.py`
   中 `InterfaceDef` 相同的风格：`__init__` 解析出具体成员属性
   （`iface.partial`、`attr.type`、`op.arguments` ……），代码生成器直接使用。

> **完整解析转换**：节点种类、`NAME`/`VALUE`/`TYPE` 属性、全部其余属性
> （`READONLY`/`STATIC`/`NULLABLE`/`PARTIAL`/`MIXIN`/`OPTIONAL`/`REQUIRED` 等标志、
> `FILENAME`/`LINENO`/`POSITION` 位置信息、`ERRORS`/`WARNINGS` 诊断、
> `REFERENCE`/`PROD` 等）以及所有子节点，一个不漏。所有 42 种解析器节点均有对应类。

### 用法

```bash
# 打印 JSON AST 到 stdout
python idl_ast.py test.idl --dump

# 写出两种格式（test.idl -> test.idl.json 与 test_ast.py）
python idl_ast.py test.idl --json-dir . --py-dir .

# 校验注册表覆盖解析器全部产生式（静态扫描 idl_parser.py）
python idl_ast.py --check

# 目录作为输入（递归收集 *.idl）
python idl_ast.py idl_parser/test_parser --json-dir out
```

### JSON 格式说明

每个节点序列化为一个对象，字段固定为：

```json
{
  "class": "Interface",          // 节点种类（与解析器产生的字符串一致）
  "name": "Test",                // NAME 属性（匿名节点为 null）
  "value": null,                 // VALUE 属性（常量/默认值/扩展属性取值，可为字符串/布尔/数组）
  "value_type": null,            // TYPE 属性（如 "float"、"DOMString"、"sequence"）
  "props": {                     // 其余全部属性
    "FILENAME": "test.idl",
    "LINENO": 2,
    "POSITION": 11,
    "ERRORS": [],
    "WARNINGS": [],
    "READONLY": true             // 布尔标志等
  },
  "children": [ /* 子节点，递归同构 */ ]
}
```

`Value`/`Default` 节点把字面量放在 `value`/`value_type`，例如
`{"class": "Value", "value": "3.14159", "value_type": "float"}`；
`ExtAttribute` 的 `[XAttr=(Foo, Bar)]` 形式 `value` 为字符串数组。

### py 类格式说明

`idl_ast.py` 采用与 `json_gen_cpp/gen_cpp_binding.py` 中 `InterfaceDef` 相同风格的
普通类：每个 AST 节点种类一个类（`FileNode`、`InterfaceNode`、`AttributeNode`、
`TypeNode` ……），`__init__` 从原始数据中解析出**具体成员属性**，代码生成器可直接
使用，无需再翻 `props`/`children` 字典：

```python
ast = idl_node_to_ast(filenode)        # -> FileNode
iface = ast.definitions[0]             # -> InterfaceNode
iface.name / iface.partial / iface.mixin / iface.inherit
iface.consts / iface.attributes / iface.operations / iface.constructors
iface.stringifiers / iface.iterables / iface.maplikes / iface.setlikes
iface.ext_attributes                   # [ExtAttributeNode, ...]（扁平列表）

attr = iface.attributes[0]             # -> AttributeNode
attr.name / attr.readonly / attr.static
attr.type.name                         # 解析后的类型名："long"、"DOMString"、"Foo"…
attr.type.nullable / attr.type.ext_attributes
attr.type.is_primitive / is_string_type / is_typeref / is_sequence /
is_union / is_promise / is_record / …

op = iface.operations[0]               # -> OperationNode
op.name / op.static / op.getter / op.setter / op.deleter
op.return_type.name                    # 返回类型（TypeNode）
op.arguments                           # [ArgumentNode, ...]（扁平列表）
arg.name / arg.optional / arg.ellipsis / arg.default.value

const.value / const.value_type         # 常量字面量（如 '3.14159' / 'float'）
key.default.value                      # 字典成员默认值
enum.items                             # [EnumItemNode, ...]
```

主要成员一览（均在 `__init__` 中赋值，可直接读写）：

| 类 | 关键成员 |
|---|---|
| `FileNode` | `definitions` |
| `InterfaceNode` / `NamespaceNode` / `DictionaryNode` | `partial`、`inherit`、`members`/`keys`、各成员分类列表、`ext_attributes` |
| `AttributeNode` | `type`、`readonly`、`inherit`、`static`、`ext_attributes` |
| `OperationNode` | `return_type`、`arguments`、`static`、`getter`/`setter`/`deleter`、`ext_attributes` |
| `ArgumentNode` | `type`、`optional`、`ellipsis`、`default`、`ext_attributes` |
| `TypeNode` | `name`（解析后的类型名）、`inner`、`nullable`、`is_*` 判定、`ext_attributes` |
| `ConstNode` | `type`、`value`、`value_type` |
| `KeyNode` | `type`、`default`、`required`、`ext_attributes` |
| `ExtAttributeNode` | `value`（字符串/数组/None）、`arguments`、`call` |
| `ErrorNode` | `message`、`prod`、`line`、`error_position` |

**信息不遗漏**：每个节点同时保留原始数据 —— `raw_name`/`raw_value`/`raw_value_type`
（解析器产出的 NAME/VALUE/TYPE 属性原文）、`props`（全部其余属性，含位置信息与诊断）、
`children`（全部子节点、保序）。成员属性只是这些原始数据的类型化视图，因此任何时刻
都可无损还原整棵树或序列化为 JSON；`idl_ast_test.py` 的 `testNoDataLoss` 逐节点并行
比对原始解析树与模型，证明属性与子节点一个不丢。

`ast_to_py_source(node)` 把整棵树渲染成可执行 Python 源码
（模块级 `AST = FileNode(...)`，导入即用，见 `test_ast.py`），
`idl_node_to_ast()` / `json_to_ast()` 可从解析器 AST 或 JSON 重建同样模型。

### 完整性保障

- `NODE_CLASSES` 注册表覆盖解析器全部产生式；`--check` 静态扫描
  `idl_parser.py` 中的 `BuildProduction`/`BuildNamed`/`BuildSpecialComment`/
  `cls = '...'` 调用，发现未注册节点种类即报错；
- `idl_ast_test.py` 对全部语料（`test.idl` + `idl_parser/test_parser/*.idl`）
  验证：转换无未知节点、JSON 往返一致、py 源码可编译且求值结果与模型完全相等。
- `gen_cpp_binding_test.py` 验证：全语料 70+ 个定义均可生成、`test.idl` 产物内容
  断言、枚举/重载/可选与变长参数/`[ScriptState]`/字典/typedef 等特性、确定性、
  生成代码花括号配对。

```bash
# 运行全部测试（需工具目录在 PYTHONPATH 上，以解析 ply）
set PYTHONPATH=%CD%
python idl_ast_test.py -v
python gen_cpp_binding_test.py -v

# 运行解析器自带测试
python idl_parser\run_tests.py
```
