# V8 桥接代码自动生成工具 (json_gen_cpp)

从 JSON 接口定义文件生成 V8 桥接层 C++ 代码（`v8_{name}.h` / `v8_{name}.cpp`），
以及对应的 C++ 接口类骨架（`{name}.h` / `{name}.cpp`），
类似于 Chromium 的 WebIDL → V8 binding 代码生成。

## 分层结构

每个 Web 接口由两部分组成：

1. **接口类**（如 `Dao`、`Event`）—— 继承 `embd::ScriptWrappable` 的 C++ 类，
   业务逻辑（`GetXxx()` / `SetXxx()` / 方法体）由你手写；
2. **V8 桥接层**（`V8Dao`、`V8Event`）—— 负责 JS ↔ C++ 的参数转换、异常处理与调用，
   由本工具链自动生成。

## 工具链

```
JSON 定义文件 ──→ gen_cpp_binding.py ──→ V8 桥接代码 (v8_{name}.h/.cpp) + struct 字典类
              ──→ gen_cpp_source.py  ──→ C++ 接口类骨架 ({name}.h/.cpp)
```

本目录（`src/tools/json_gen_cpp/`）文件一览：

| 文件 | 作用 |
|---|---|
| `gen_cpp_binding.py` | **主生成器**：`*.json` → `v8_{name}.h/.cpp`（V8 桥接）+ struct → `{name_lower}.h/.cpp`（DictionaryBase 子类）；构建时由 xmake 自动调用 |
| `gen_cpp_source.py` | `*.json` → 接口类骨架 `{name}.h/.cpp`（空实现，供手写填充） |
| `code_template.py` | V8 桥接层 `.h/.cpp` 的代码模板 |
| `type_map.py` | JSON/IDL 类型 ↔ C++ 类型映射与类型解析。类型表达式解析为 **`IDLType` 对象**（与 idl 工具链的 `TypeNode` 对齐），携带类型名/种类/可空等信息；同时保留字符串辅助 API（`is_*_type` / `get_*_type` 等） |
| `type_map_test.py` | 类型解析单元测试（`python -m unittest type_map_test -v`） |
| `utils.py` | 命名转换、缩进等共享辅助 |
| `json5/` | 内置 json5 解析器（支持注释、尾部逗号） |

> 主生成器原名为 `gen_json_binding.py`，已改名为 `gen_cpp_binding.py`（与 idl 工具链对齐）。

## 类型映射 (JSON/IDL ↔ C++)

### 基础类型

| JSON/IDL 类型 | C++ 类型 | 说明 |
|---|---|---|
| `any` | `embd::ScriptValue` | JS 任意值 |
| `object` | `embd::ScriptObject` | JS 对象 |
| `null` | `std::nullptr_t` | |
| `undefined` | `embd::JSUndefined` | |
| `string` | `embd::String` | 作参数时为 `const embd::String&` |
| `boolean` | `bool` | 布尔 |
| `int16` / `short` | `int16_t` | 16位整型 |
| `uint16` / `unsigned short` | `uint16_t` | 无符号16位整型 |
| `int32` / `long` | `int32_t` | 32位整型 |
| `uint32` / `unsigned long` | `uint32_t` | 无符号32位整型 |
| `int64` / `long long` | `int64_t` | 64位整型 |
| `uint64` / `unsigned long long` | `uint64_t` | 无符号64位整型 |
| `double` | `double` | 浮点数 |
| `...` | `std::vector<embd::ScriptValue>` | 不定参数。参数中必须在最后一个 |

### 复合类型

| JSON/IDL 类型 | C++ 类型 | 说明 |
|---|---|---|
| `function<T>` | `T*` | 回调函数；`T` 需继承 `embd::CallbackFunctionBase` 且构造函数唯一、参数为 `v8::Local<v8::Object>` |
| `array<T>` | `std::vector<T>` | `T` 为接口/结构体类型时生成 `std::vector<T*>` |
| `promise<T>` | `embd::ScriptPromise<T>` | Promise 返回值 |
| *其他名称* | `类型名*` | 自定义接口/结构体类型（指针传递，自动生成前置声明与依赖头） |

### 可空类型（`?`）

与 webidl/`idl_gen_cpp` 一致，类型后可加 `?` 后缀表示**可能为 null**，
如 `string?` 表示 string 类型且可能为 null、`Foo?` 表示接口类型 `Foo` 且可能为 null：

```json5
{ "name": "parentNode", "readonly": true, "return": "Node?" },
{ "name": "label",      "readonly": true, "return": "string?" },
{ "name": "pick", "args": [ "Foo?", "optional string?" ], "return": "string?" },
```

- `?` 可与 `optional ` 前缀、复合类型组合：`optional Foo?`、`array<Foo>?`、
  `array<string?>`（元素可空）均可解析；
- 解析（`type_map.py`）把类型表达式解析为 **`IDLType` 对象**（与 idl 工具链的
  `TypeNode` 对齐），`nullable` 字段携带"可能为 null"信息；
- **不影响生成的 C++ 类型**（与 idl 工具链一致）：对象/接口类型本身是指针，
  已可为 null；基类型按原类型生成。

生成的 V8 桥接代码会消费 `nullable` 信息（与 idl 工具链行为一致）：

- **参数 / 属性值**：可空字符串（`string?`）与接口/结构体/回调类型（`Foo?`）
  的参数检查放行 JS `null`/`undefined`（`embd::NullableArgItem`），转换层把
  null 转成 `embd::String` 的 Null 态或空指针，C++ 实现可直接读取；
- **返回值**：可空字符串返回值以 `embd::V8ReturnValue::kNullable` 设置，
  `embd::String` 的 Null 态转成 JS `null`；对象类型本身是指针（`nullptr` →
  JS `null`），无需标记；
- **数值/复合类型在 C++ 侧没有 null 表示**：`?` 不改变其参数检查与返回值
  设置（JS `null` 仍按类型错误抛 `TypeError`）。

对应运行时见 `src/embedder/check_argument.h` 与
`src/embedder/v8_get_set_value.h`；生成行为测试在 `type_map_test.py`。

## JSON 结构说明

JSON 定义文件使用 json5 语法（支持注释与尾部逗号），以 `src/interface/` 下的
`dao.json`、`event.json` 为参考：

```json5
{
  // ── 命名空间（生成代码所在的 C++ 命名空间） ──
  "namespace": "qtv8",

  // ── 接口定义 ──
  "interface": {
    "name": "Dao",               // 接口名（PascalCase）
    "class_name": "Dao",         // [可选] C++ 类名，缺省用 name（多类实现同一接口时防冲突）
    "parent": null,              // 父接口名，无父类为 null
    // 说明：v8::CppHeapPointerTag 的 "tag"/"max_subclass_tag" 无需（也不应）手工
    // 填写 —— 生成器按全部接口的继承关系自动分配（见"tag 自动分配"一节）。
    // "LegacyNoInterfaceObject": true,  // [可选] 不生成构造函数回调；其 "Exposed" 失效
    "Exposed": [ "Dao" ],        // [可选] 该接口暴露到名为 "Dao" 的接口上（可多个/字符串）
  },

  // ── 构造器 ──
  "constructor": {
    "args": [ "string", "optional uint32" ],
    // 参数类型列表。以 "optional " 前缀标识可选参数，所有可选参数必须位于必选参数之后。

    "Illegal": true,          // [可选] 构造函数不可调用，JS new Xxx() 抛 "Illegal constructor"
    "ExceptionState": true,   // [可选] C++ Create() 需传入 embd::ExceptionState& 参数
    "ScriptState": true,      // [可选] C++ Create() 需传入 embd::ScriptState* 参数
  },

  // ── 数据结构体（每个 struct 会额外生成独立的 {struct_lower}.h/.cpp） ──
  "structs": [
    {
      "name": "HttpResponse",
      "fields": [
        { "name": "status_code",  "type": "int32",  "default_value": "" },
        { "name": "body",         "type": "string", "default_value": "" },
      ]
    }
  ],

  // ── 常量 ──
  "constants": [
    { "name": "NONE", "value": 0 },
  ],

  // ── 属性访问器 (getter/setter) ──
  "attributes": [
    { "name": "dao", "readonly": true, "return": "Dao", "kInstance": true },
    // "rename": "name_" 原来的 c++ 名可能与某些宏冲突，则用 rename 来重新定义函数名，
    //            js 层函数名仍为 name, c++ 中需要实现为 GetName_ 或 SetName_
    // 附加修饰符:
    //   "ExceptionState": true    —— getter/setter 都注入 embd::ExceptionState&
    //   "ScriptState": true       —— getter/setter 都注入 embd::ScriptState*
    //   "GetCallWith": [ "ScriptState", "ExceptionState" ]  —— 仅 getter 注入
    //   "SetCallWith": [ "ScriptState", "ExceptionState" ]  —— 仅 setter 注入
  ],

  // ── 成员方法 ──
  "operations": [
    { "name": "atob", "args": [ "string" ], "return": "string", "ExceptionState": true, "kInstance": true },
    {
      "name": "setTimeout",
      "args": [ "TimerCallback", "optional uint64", "..." ],
      // "..." 表示后面的参数个数和类型不确定，对应 c++ 绑定类型为 std::vector<embd::ScriptValue>
      "return": "int64",
      "kInstance": true,
      "ScriptState": true,
    },
  ],

  // ── handler（自定义属性拦截器，Named / Indexed） ──
  // 注意：key 为复数 "handlers"；type 为 "string" 时生成 Named* 回调，
  // type 为数值类型（uint32 等）时生成 Indexed* 回调
  "handlers": [
    { "name": "getter", "type": "string", "return": "string", },
    { "name": "setter", "type": "uint32", "arg": "Event", "return": "Event", },
  ]
}
```

> 说明：旧的单数形式 `"handler": [{ "name": "getter", "args": [...] }]` 不会被解析，
> 请使用上面的 `handlers` 复数格式。
> 旧的 `"exposed_constructs"` 字段已被接口级 `"Exposed"` 规则替代（见下节），
> 该字段保留读取但不再用于生成。

## 接口暴露（"Exposed" 规则）

与 idl 工具链的 `[Exposed=...]` 扩展属性对应，json 的接口级 `"Exposed"` 规则声明
**该接口要暴露到哪个接口上**，生成器自动收集并为目标接口生成暴露代码：

```json5
"interface": {
  "name": "Event",
  "Exposed": [ "Dao" ],   // 字符串或数组；目标为任意接口名
}
```

- `--gen-info-file` 收集时自动汇总：`__exposed_constructs__: {"Dao": [["Dao","Dao"], ["Event","Event"], ...]}`
- 目标接口（如 Dao）生成时自动产出：
  `{Type}ExposedConstructCallback`、`exposedConstructs[]` 配置、
  `embd::InstallExposedConstructs(...)` 调用，以及依赖头 `#include "v8_{type}.h"`；
- **暴露目标不要求是全局对象**（无需 Global 声明），任意接口名即可；
- 接口带 `"LegacyNoInterfaceObject": true` 时**没有构造函数，其 `"Exposed"` 失效**
  （不作为暴露源收集，与 idl 侧 `[LegacyNoInterfaceObject]` 语义一致）。

## tag 自动分配（kThisTag / kMaxSubclassTag）

每个接口绑定类（`V8{Name}`）在 V8 cppgc 堆上占有一个 `v8::CppHeapPointerTag`
（`kThisTag`），并声明覆盖自身及全部子孙的 tag 区间
`[kThisTag, kMaxSubclassTag]`（`kTagRange`）。V8 解包
（`v8::Object::Unwrap` → `ToWrappableUnsafe`）用该区间校验对象类型，因此 tag
必须与接口继承关系一致：父接口区间覆盖全部子孙、各接口区间互不重叠。

`tag` / `max_subclass_tag` **由生成器自动分配，接口文件里无需填写**（旧定义文件
中的字段保留但不再参与生成）：

- `build_name_map`（`--gen-info-file`）扫描全部 `.json` 后，按**接口继承森林**
  做一次 DFS 前序遍历（根与兄弟节点都按接口名排序），第 n 个访问到的接口
  `tag = n + 256`（0..255 预留给 embedder / 手工类）；
- `max_subclass_tag` = 子树（含自身）内最大 tag；
- 分配结果以 `parent` / `tag` / `max_subclass_tag` 字段写入各接口在
  `interface_name_map.json` 的映射项，单文件生成时直接从缓存读取，保证所有
  文件编号一致。

> 与 idl 工具链使用同一套算法与排序，因此同名的 `.json` / `.webidl` 接口
> （继承关系相同）生成完全相同的 tag；新增/删除接口后任一文件变更都会让
> 缓存重建并整体重新分配，编号自动保持一致。

## 字段修饰符说明

在 `attributes`、`operations`、`constants`、`constructor` 等节点中，
以下字段直接作为 boolean 修饰符使用：

| 修饰符 | 适用对象 | 说明 |
|---|---|---|
| `kInstance` | attributes / operations / constants | 定义在实例对象上 |
| `kPrototype` | attributes / operations / constants | 定义在原型对象上 |
| `kInterface` | attributes / operations / constants | 定义在构造函数对象上；operation 生成 `static` 方法 |
| `Illegal` | constructor | 构造函数不可调用，抛 "Illegal constructor" |
| `ExceptionState` | constructor / attributes / operations / handlers | C++ 回调注入 `embd::ExceptionState&` 参数 |
| `ScriptState` | constructor / attributes / operations / handlers | C++ 回调注入 `embd::ScriptState*` 参数（第一个参数） |
| `static` | operations | 该函数为静态函数，对应c++中应实现名为 `Static + 函数名` 的类静态函数 |
| `GetCallWith` | attributes | 仅 getter 注入 `ScriptState` / `ExceptionState` |
| `SetCallWith` | attributes | 仅 setter 注入 `ScriptState` / `ExceptionState` |
| `readonly` | attributes | 只读属性（不生成 setter） |
| `LegacyNoInterfaceObject` | interface | 不生成构造函数回调；其 `"Exposed"` 失效（不暴露到任何目标） |
| `Exposed` | interface | 暴露到目标接口（自动收集生成暴露代码） |

> 说明：`ScriptState` / `ExceptionState` 与 `GetCallWith` / `SetCallWith` 同时存在时，
> 布尔形式的 `ScriptState` / `ExceptionState` 优先。

## 参数类型规则

1. **必选参数**：直接写类型名，如 `"string"`、`"uint32"`、`"Node"`
2. **可选参数**：以 `"optional "` 前缀标识，如 `"optional string"`、`"optional uint32"`、`"optional int64"`
3. 可选参数必须出现在所有必选参数之后
4. 多词类型（如 `"long long"`、`"unsigned long long"`）加 `optional` 前缀后写作 `"optional long long"`
5. 复合类型 `function<T>` / `array<T>` / `promise<T>` 同样可加 optional 前缀，如 `"optional function<OnCallback>"`
6. 可空类型以 `?` 后缀标识（同 webidl/idl），可加在基类型/自定义类型/复合类型之后，
   如 `"string?"`、`"Node?"`、`"optional Foo?"`、`"array<Foo>?"`（见"可空类型"一节）

## 工具用法

### 1. 生成 V8 桥接代码（主生成器）

```bash
python gen_cpp_binding.py --input <file.json> --root-dir <dir> --output-dir <dir> [--gen-info-file] [--dry-run]
```

- `--input`：单个 `.json` 文件
- `--root-dir`：json 接口根目录（扫描所有 `.json` 建立接口映射与暴露关系）。未指定抛异常
- `--output-dir`：生成目录（`v8_` 头文件使用裸文件名，供构建目录解析）。未指定抛异常
- `--gen-info-file`：只收集信息不生成代码（见下方工作流）

**推荐工作流**（一个 .json 调用一次生成，避免每次重复扫描全部文件）：

```bash
# 1. 一次性收集所有 .json 的接口信息（接口映射 + 暴露关系），写入 interface_name_map.json
python gen_cpp_binding.py --root-dir src/interface --gen-info-file --output-dir build/gen/v8_bindings

# 2. 每个 .json 单独生成（从缓存读取跨文件信息，只解析当前文件）
python gen_cpp_binding.py --input src/interface/dao.json --root-dir src/interface --output-dir build/gen/v8_bindings
python gen_cpp_binding.py --input src/interface/event.json --root-dir src/interface --output-dir build/gen/v8_bindings
```

生成文件：`v8_{name_lower}.h`、`v8_{name_lower}.cpp`，以及每个 struct 对应的 `{struct_lower}.h/.cpp`。

### 2. 生成 C++ 接口类骨架

```bash
python gen_cpp_source.py --input <dir> --type-map <interface_name_map.json> [--dry-run]
```

扫描 `--input` 下所有 `.json`，为每个接口生成继承 `embd::ScriptWrappable`（或 `parent`）的
接口类头文件与实现文件（`{name_lower}.h` / `{name_lower}.cpp`），方法体为空实现，供后续手写填充。
`--type-map` 指定接口名映射文件（同时用于解析跨文件依赖头）。

### 3. 格式化 JSON

```bash
python format_json.py [<file_or_dir> ...] [--dry-run] [--verbose]
```

将 JSON 统一为 test.json 风格：尾部逗号、简单对象/数组内联为一行、复杂对象多行 2 空格缩进。
默认处理 `src/core` 目录，可指定多个文件或目录（工具位于 `src/tools/format_json.py`）。

## 接口信息缓存（interface_name_map.json）

`--gen-info-file` 生成的 `interface_name_map.json` 除接口名 → 文件信息映射外，还包含
保留键（普通接口名不会使用 `__` 前缀）：

| 键 | 内容 |
|---|---|
| `__exposed_constructs__` | 暴露关系 `{目标接口名: [[接口名, class_name], ...]}` |
| `__files__` | 参与收集的 `.json` 文件快照 `{相对路径: mtime}` |

各 `v8_interface` 映射项除 `type/file_name/class_name/iface_name/structs` 外还带
`parent`（父接口名，继承关系来源）以及自动分配的 `tag` / `max_subclass_tag`
（见"tag 自动分配"一节），供单文件生成时直接使用。

缓存失效检测基于**文件快照对比**：新增 / 修改 / **删除** 任一 `.json` 文件都会改变快照，
触发缓存重建（纯 mtime 比较无法发现被删除的文件）。旧格式缓存（无保留键，或
`v8_interface` 项缺少 `parent`/`tag`/`max_subclass_tag`）自动重建。

## xmake 集成

`src/interface/xmake.lua` 中 `interface` 目标通过 `add_rules("json-gen-cpp")`
（规则定义于 `src/tools/xmake.lua`）在 `on_config` 钩子自动生成 V8 桥接代码：

- 先执行 `gen_cpp_binding.py --gen-info-file` 收集全部接口信息
- 对每个 `.json` 增量生成：源文件缺失、**任一 .json 变更**（含跨文件的暴露关系，
  通过 `interface_name_map.json` 的 mtime 判断）或生成脚本更新时重新生成
- 生成的 `v8_*.cpp` 自动加入编译目标，`gen/.../rules/v8/json` 加入 include 路径
- `on_clean` 时清空生成目录

```bash
xmake build interface
```

> 增量检测说明：修改任意一个 .json（如 `event.json` 的 `LegacyNoInterfaceObject`）
> 会导致 `interface_name_map.json` 重建（mtime 变新），因此暴露关系受影响的其他
> 接口（如 `v8_dao.cpp`）也会重新生成，避免编译缓存下残留陈旧暴露代码。

## 生成产物说明

`v8_{name}.h` 内容：

- `class V8{Name} final : public embd::V8InterfaceBridge<V8{Name}, {Name}>`
- `GetWrapperTypeInfo()` 返回 `WrapperTypeInfo`
- V8 ≥ 13 时生成 `kThisTag` / `kMaxSubclassTag` / `kTagRange`（`CppHeapPointerTag`）
- `InstallInterfaceTemplate` / `InstallContextDependentProperties`
- handler 回调声明（`Named/IndexedPropertyGetterCallback` 等）

`v8_{name}.cpp` 内容：

- 属性 getter/setter 回调（`embd::V8GetArgValue` / `embd::V8SetReturnValue`）
- 方法回调（必选参数检查 `embd::CheckRequireArgs`、可选参数 `embd::CheckOptionArg`）
- 构造函数回调（`{Name}ConstructCallback`）
- 拦截器回调（Named / Indexed）
- `InstallInterfaceTemplate` 中安装常量、属性、方法，以及 **`Exposed` 规则自动收集的
  暴露接口**（`exposedConstructs[]` + `embd::InstallExposedConstructs`）
- 自动处理 Windows 宏冲突（如 `GetMessage` / `SetPort` 等，生成 `#undef` 保护块）

## 新增接口工作流

1. 编写 `src/interface/xxx.json`（可参考 `dao.json` / `event.json`）
2. 运行 `gen_cpp_source.py` 生成接口类骨架，或手写 `xxx.h/.cpp`（继承 `embd::ScriptWrappable`）
3. 在接口类中实现 `Create()`、`GetXxx()` / `SetXxx()`、方法体
4. 需要暴露到某接口（如全局对象 Dao）时，在接口定义中加 `"Exposed": ["Dao"]`
   （暴露到任意接口均可用此规则；`LegacyNoInterfaceObject` 接口的 Exposed 失效）
5. 重新构建，xmake 自动收集信息并增量生成：

   ```bash
   xmake build interface
   ```
