# V8 桥接代码自动生成工具 (json_gen_cpp)

从 JSON 接口定义文件生成 V8 桥接层 C++ 代码（`v8_{name}.h` / `v8_{name}.cpp`），
以及对应的 C++ 接口类骨架（`{name}.h` / `{name}.cpp`），
类似于 Chromium 的 WebIDL → V8 binding 代码生成。

## 分层结构

每个 Web 接口由两部分组成：

1. **接口类**（如 `Window`、`Node`）—— 继承 `embd::ScriptWrappable` 的 C++ 类，
   业务逻辑（`GetXxx()` / `SetXxx()` / 方法体）由你手写；
2. **V8 桥接层**（`V8Window`、`V8Node`）—— 负责 JS ↔ C++ 的参数转换、异常处理与调用，
   由本工具链自动生成。

## 工具链

```
JSON 定义文件 ──→ gen_cpp_source.py ──────→ C++ 接口类骨架 ({name}.h/.cpp)
              ──→ gen_json_binding.py ─────→ V8 桥接代码 (v8_{name}.h/.cpp)
              ──→ gen_optional_overloads.py → 可选参数重载头 (core_optional_overloads.h)
```

本目录（`src/tools/json_gen_cpp/`）文件一览：

| 文件 | 作用 |
|---|---|
| `gen_json_binding.py` | **主生成器**：`*.json` → `v8_{name}.h/.cpp`（构建时由 xmake 自动调用） |
| `gen_cpp_source.py` | `*.json` → 接口类骨架 `{name}.h/.cpp`（空实现，供手写填充） |
| `gen_optional_overloads.py` | 扫描含可选参数的接口，生成便捷重载头 `core_optional_overloads.h` |
| `code_template.py` | V8 桥接层 `.h/.cpp` 的代码模板 |
| `type_map.py` | JSON/IDL 类型 ↔ C++ 类型映射与复合类型解析 |
| `json5/` | 内置 json5 解析器（支持注释、尾部逗号） |

> JSON 格式化工具 `format_json.py` 位于 `src/tools/`（本目录的上层）。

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

## JSON 结构说明

JSON 定义文件使用 json5 语法（支持注释与尾部逗号），以 `test.json`、`window.json` 为参考：

```json5
{
  // ── 命名空间（生成代码所在的 C++ 命名空间） ──
  "namespace": "dweb",

  // ── 接口定义 ──
  "interface": {
    "name": "Window",               // 接口名（PascalCase）
    "class_name": "DOMWindow",      // 如果一个接口有多个类可实现，为防止c++类名冲突则使用该字段
    "parent": "WindowProperties",   // 父类名，无父类为 null
    "tag": 461,                     // 类型标签（v8::CppHeapPointerTag）
    "max_subclass_tag": 461,        // 最大子类标签
    // "NoInterfaceObject": true,   // [可选] 不暴露为可构造对象，并删除原型上的 constructor
  },

  // ── 构造器 ──
  "constructor": {
    "args": [ "string", "optional uint32" ],
    // 参数类型列表。以 "optional " 前缀标识可选参数，所有可选参数必须位于必选参数之后。
    // 示例: "string" → 必选; "optional uint32" → 可选; "optional long long" → 可选多词类型

    "Illegal": true,          // [可选] 构造函数不可调用，JS new Xxx() 抛 "Illegal constructor"
    "ExceptionState": true,   // [可选] C++ Create() 需传入 embd::ExceptionState& 参数
    "ScriptState": true,      // [可选] C++ Create() 需传入 embd::ScriptState* 参数
  },

  // ── 数据结构体（每个 struct 会额外生成独立的 {struct_lower}.h/.cpp） ──
  "structs": [
    {
      "name": "Result",
      "fields": [
        { "name": "url",          "type": "string", "default_value": "" },
        { "name": "path",         "type": "string", "default_value": "" },
        { "name": "status_code",  "type": "uint32", "default_value": 200 },
      ]
    }
  ],

  // ── 常量 ──
  "constants": [
    { "name": "NONE", "value": 0 },
  ],

  // ── 属性访问器 (getter/setter) ──
  "attributes": [
    // 只读属性，返回 Window 类型，定义在实例上
    { "name": "window", "readonly": true, "return": "Window", "kInstance": true },
    // 读写属性，返回 string 类型，定义在实例上
    { "name": "name", "rename": "name_", "readonly": false, "return": "string", "kInstance": true },
    // "rename": "name_" 原来的 c++ 名可能与某些宏冲突，则用 rename 来重新定义函数名，js 层函数名仍为 name, c++ 中需要实现为 GetName_ 或 SetName_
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
      // 回调参数类型（如 "TimerCallback" 或 "function<OnCallback>"）
      // 对应的回调类需继承 embd::CallbackFunctionBase，且构造函数唯一、参数为 v8::Local<v8::Object>
      "args": [ "TimerCallback", "optional uint64", "..." ],
      // ... 表示后面的参数个数和类型不确定，对应 c++ 绑定类型为 std::vector<embd::ScriptValue>
      "return": "int64",
      "kInstance": true,
      "ScriptState": true,
    },
    {
      "name": "toJson",     // 绑定的 c++ 函数名为 ToJson
      "rename": "reToJson", // 原来的 c++ 名可能与某些宏冲突，则用 rename 来重新定义函数名，js 层函数名仍为 toJson, c++ 中需要实现为 ReToJson.
      "args": [ "Params", "array<any>", "promise<undefined>", "function<OnCallback>", "optional Result" ],
      "return": "promise<undefined>",
      "ExceptionState": true,
      // 表示该函数为静态函数，对应c++中应实现名为 StaticToJson 的类静态函数
      "static": true,
      // 在实例对象、原型对象、构造函数对象中都定义
      "kInstance": true,
      "kPrototype": true,
      "kInterface": true,
    },
  ],

  // ── 暴露的内部接口构造函数（仅挂到全局对象上） ──
  "exposed_constructs": [
    { "name": "Window",  "type": "Window",  "kInstance": true },
    { "name": "Event",   "type": "Event",   "kInstance": true },
  ],

  // ── handler（自定义属性拦截器，Named / Indexed） ──
  // 注意：key 为复数 "handlers"；type 为 "string" 时生成 Named* 回调，
  // type 为数值类型（uint32 等）时生成 Indexed* 回调
  "handlers": [
    { "name": "getter",     "type": "string", "return": "string", },
    { "name": "setter",     "type": "uint32", "arg": "Event", "return": "Event", },
    { "name": "query",      "type": "string", },
    { "name": "deleter",    "type": "uint32", "return": "Event", },
    { "name": "enumerator", "type": "string", },
    { "name": "definer",    "type": "uint32", },
    { "name": "descriptor", "type": "string", },
  ]
}
```

> 说明：旧的单数形式 `"handler": [{ "name": "getter", "args": [...] }]`（如 `window.json`）
> 不会被解析，请使用上面的 `handlers` 复数格式。

## 字段修饰符说明

在 `attributes`、`operations`、`constants`、`constructor`、`exposed_constructs` 等节点中，
以下字段直接作为 boolean 修饰符使用：

| 修饰符 | 适用对象 | 说明 |
|---|---|---|
| `kInstance` | attributes / operations / constants / exposed_constructs | 定义在实例对象上 |
| `kPrototype` | attributes / operations / constants | 定义在原型对象上 |
| `kInterface` | attributes / operations / constants | 定义在构造函数对象上；operation 生成 `static` 方法 |
| `Illegal` | constructor | 构造函数不可调用，抛 "Illegal constructor" |
| `ExceptionState` | constructor / attributes / operations / handlers | C++ 回调注入 `embd::ExceptionState&` 参数 |
| `ScriptState` | constructor / attributes / operations / handlers | C++ 回调注入 `embd::ScriptState*` 参数（第一个参数） |
| `static` | operations | 该函数为静态函数，对应c++中应实现名为 `Static + 函数名` 的类静态函数 |
| `GetCallWith` | attributes | 仅 getter 注入 `ScriptState` / `ExceptionState` |
| `SetCallWith` | attributes | 仅 setter 注入 `ScriptState` / `ExceptionState` |
| `readonly` | attributes | 只读属性（不生成 setter） |
| `NoInterfaceObject` | interface | 不生成 `Create()` 工厂；原型上删除 `constructor`；不作为可构造对象暴露 |

> 说明：`ScriptState` / `ExceptionState` 与 `GetCallWith` / `SetCallWith` 同时存在时，
> 布尔形式的 `ScriptState` / `ExceptionState` 优先。
> `test.json` 中的 `CachedAttribute` 为保留字段，当前生成器尚未处理。

## 参数类型规则

1. **必选参数**：直接写类型名，如 `"string"`、`"uint32"`、`"Node"`
2. **可选参数**：以 `"optional "` 前缀标识，如 `"optional string"`、`"optional uint32"`、`"optional int64"`
3. 可选参数必须出现在所有必选参数之后
4. 多词类型（如 `"long long"`、`"unsigned long long"`）加 `optional` 前缀后写作 `"optional long long"`
5. 复合类型 `function<T>` / `array<T>` / `promise<T>` 同样可加 optional 前缀，如 `"optional function<OnCallback>"`

## 工具用法

### 1. 生成 V8 桥接代码（主生成器）

```bash
python gen_json_binding.py <input> [--output-dir <dir>] [--dry-run]
```

- `<input>` 可以是单个 `.json` 文件，也可以是目录（递归扫描目录下所有 `*.json`）
- `--root-dir` 为 json 接口根目录。未指定抛异常
- 指定 `--output-dir` 时，`v8_` 头文件使用裸文件名（供构建目录解析），接口名→文件名映射缓存 `interface_name_map.json` 写入该目录。未指定抛异常
- `--dry-run` 只打印生成代码，不写入文件

```bash
# 生成单个接口
python gen_json_binding.py src/core/dom/node.json --root-dir src/core --output-dir build/gen/v8_bindings
# 生成到构建目录（与 xmake 行为一致）
python gen_json_binding.py src/core  --root-dir src/core --output-dir build/gen/v8_bindings
# 预览
python gen_json_binding.py src/core/window.json --dry-run  --root-dir src/core --output-dir build/gen/v8_bindings
```

生成文件：`v8_{name_lower}.h`、`v8_{name_lower}.cpp`，以及每个 struct 对应的 `{struct_lower}.h/.cpp`。
接口名 → 文件名（小写）映射自动扫描 `src/core` 下所有 `.json` 建立，缓存于构建目录的 `gen/.../interface_name_map.json`；
不在映射中的名字回退到 PascalCase → snake_case 算法转换。

### 2. 生成 C++ 接口类骨架

```bash
python gen_cpp_source.py --input <dir> --type-map <interface_name_map.json> [--dry-run]
```

扫描 `--input` 下所有 `.json`，为每个接口生成继承 `embd::ScriptWrappable`（或 `parent`）的
接口类头文件与实现文件（`{name_lower}.h` / `{name_lower}.cpp`），方法体为空实现，供后续手写填充。
`--type-map` 指定接口名映射文件（同时用于解析跨文件依赖头）。

### 3. 生成可选参数重载头

```bash
python gen_optional_overloads.py [--core-dir src/core] [--output core_optional_overloads.h] [--dry-run]
```

扫描 `src/core` 下所有 `.json`，为含可选参数的构造函数/方法生成便捷内联重载，
合并输出为一个头文件（默认 `core_optional_overloads.h`）。

### 4. 格式化 JSON

```bash
python format_json.py [<file_or_dir> ...] [--dry-run] [--verbose]
```

将 JSON 统一为 test.json 风格：尾部逗号、简单对象/数组内联为一行、复杂对象多行 2 空格缩进。
默认处理 `src/core` 目录，可指定多个文件或目录。

## xmake 集成

`src/core/xmake.lua` 中 `webcore` 目标通过 `on_config` 钩子自动生成 V8 桥接代码：

- 扫描 `src/core/**/*.json`
- 对每个 JSON 调用 `gen_json_binding.py <file> --output-dir <builddir>/gen/v8_bindings`
- 仅在 JSON 或生成脚本（`gen_json_binding.py` / `code_template.py` / `type_map.py`）更新后增量重新生成
- 生成的 `v8_*.cpp` 自动加入编译目标，`gen/v8_bindings` 加入 include 路径
- `on_clean` 时清空 `gen/v8_bindings` 目录

```bash
xmake build webcore
```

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
- `InstallInterfaceTemplate` 中安装常量、属性、方法、暴露构造函数
- 自动处理 Windows 宏冲突（如 `GetMessage` / `SetPort` 等，生成 `#undef` 保护块）

## 新增接口工作流

1. 编写 `src/core/xxx/xxx.json`（可参考 `window.json` / `test.json`）
2. 运行 `gen_cpp_source.py` 生成接口类骨架，或手写 `xxx.h/.cpp`（继承 `embd::ScriptWrappable`）
3. 在接口类中实现 `Create()`、`GetXxx()` / `SetXxx()`、方法体
4. 如需从 JS 全局构造，在 `window.json` 的 `exposed_constructs` 中登记新接口
5. 重新构建，xmake 自动生成并编译 V8 桥接代码：

   ```bash
   xmake build webcore
   ```