# V8 IDL 绑定工具 (idl_gen_cpp)

Web IDL → V8 桥接代码生成工具链（参照 Chromium 的 WebIDL → V8 binding 代码生成），
流水线：`.idl` → `idl_parser`（AST）→ `idl_ast`（类型化 py 类）→ C++ 生成器。

目录布局与 `json_gen_cpp/` 一一对应（`code_template` / `type_map` / `utils` /
`gen_cpp_source` / `gen_cpp_binding`）：

| 路径 | 作用 |
|---|---|
| `idl_parser/` | Web IDL 解析器（基于 PLY），输出通用 `IDLNode` AST（节点类型为字符串，如 `Interface`、`Type`） |
| `ply/` | 内置 PLY 词法/语法分析库 |
| `json5/` | 内置 json5 解析器（供 interface_name_map 等 json5 场景使用） |
| `idl_ast.py` | **AST 转换器**：把 `idl_parser` 的 AST 完整转换为 **JSON 格式** 与 **py 类格式**（InterfaceDef 风格成员属性） |
| `code_template.py` | C++ 代码模板：复用 `json_gen_cpp/code_template.py`（importlib 加载，单一模板源）+ IDL 专属模板（枚举/typedef/联合类型/重载分发） |
| `type_map.py` | 类型映射：字符串驱动（与 json 工具链同款 `get_type_cpp`/`is_base_idl_type` 等）+ `TypeNode` 辅助（`GetTypeCpp`/`IsBaseType` 等） |
| `utils.py` | 共享辅助：命名转换、缩进、扩展属性查询、IDL 文件解析等 |
| `gen_cpp_source.py` | **骨架生成器**：接口 → `{name_lower}.h/.cpp`；枚举/typedef → 头文件 |
| `gen_cpp_binding.py` | **V8 桥接生成器**：接口 → `v8_{name_lower}.h/.cpp`；字典 → `v8_{name_lower}.h/.cpp`（`V8{Name}` + `embd::DictionaryBase` 子类）；联合类型 → `v8_union_{成员}.h/.cpp`；暴露关系自动生成 |
| `idl_ast_test.py` | AST 转换环节的测试 |
| `gen_cpp_binding_union_test.py` | 联合类型生成环节的测试 |
| `gen_cpp_binding_dictionary_test.py` | 字典命名测试（`v8_{name}.h/.cpp` + `class V8{Name}`） |

> `gen_v8_binding.py` 已并入 `gen_cpp_binding.py`（V8 桥接 + 字典生成 + 暴露生成，
> 与 json 工具链同构）。

## 生成 C++ 类

解析 `.idl` 得到 py 类模型后，按定义生成 C++ 文件：

| 定义 | 生成文件 |
|---|---|
| `interface` | `{name_lower}.h/.cpp`（骨架由 gen_cpp_source.py 生成）+ `v8_{name_lower}.h/.cpp`（桥接由 gen_cpp_binding.py 生成） |
| `dictionary` | `v8_{name_lower}.h/.cpp`（`class V8{Name} : embd::DictionaryBase`，由 gen_cpp_binding.py 生成，对应 json 的 dictionaries） |
| `enum` | `{name_lower}.h`（`enum class`，gen_cpp_source.py） |
| `typedef`（普通类型） | `{name_lower}.h`（`using` 别名，gen_cpp_source.py） |
| `typedef`（**联合类型**） | `v8_union_{成员名}.h/.cpp`（联合类型类 + 全部别名，由 gen_cpp_binding.py 生成，见"联合类型"一节） |

### 生成 V8 桥接（主生成器）

```bash
python gen_cpp_binding.py --input <file.idl> --root-dir <dir> --output-dir <dir> [--gen-info-file] [--dry-run]
```

- `--input`：单个 `.idl` 文件
- `--root-dir`：idl 接口根目录（扫描所有 `.idl` 建立接口映射与暴露关系）。**未指定抛异常**
- `--output-dir`：生成目录。**未指定抛异常**
- `--namespace`：C++ 命名空间（默认 `qtv8`）
- `--gen-info-file`：只收集信息不生成代码（见下方工作流）

**推荐工作流**（一个 .idl 调用一次生成，避免每次重复解析全部文件）：

```bash
# 1. 一次性收集所有 .idl 的接口信息（接口名集合 + 全局对象 + 暴露关系），
#    写入 interface_name_map.json（含文件快照，删除/新增/修改任一 .idl 都会重建）
python gen_cpp_binding.py --root-dir src/interface --gen-info-file --output-dir build/gen/idl_bindings

# 2. 每个 .idl 单独生成（从缓存读取跨文件信息，只解析当前文件）
python gen_cpp_binding.py --input src/interface/dao.idl --root-dir src/interface --output-dir build/gen/idl_bindings
python gen_cpp_binding.py --input src/interface/event.idl --root-dir src/interface --output-dir build/gen/idl_bindings
```

### 生成接口骨架

```bash
python gen_cpp_source.py <input> --root-dir <dir> --output-dir <dir> [--namespace dweb] [--dry-run]
```

仅生成接口类骨架（`{name_lower}.h/.cpp`）、枚举头、typedef 头；dictionary 由
`gen_cpp_binding.py` 生成（与 json 工具链布局一致）。

### 生成内容

- **接口骨架**：`Create()`（每个 `constructor` 一个重载）、`static constexpr` 常量、
  `Get/Set` 属性访问器（`readonly` 只生成 getter）、成员方法（`static` 生成
  `StaticXxx`）；`[CallWith=ScriptState]` / `[RaisesException]` 等扩展属性注入对应参数；
  可选参数生成 `= {}` 默认值；父类继承 `embd::ScriptWrappable`（或 IDL 父接口）。
- **V8 桥接**：构造函数/属性/操作回调、可选参数 `embd::CheckOptionArg`、变长参数
  `embd::V8GetVariadicArgValue`、同名操作与多构造器的按参数个数重载分发、
  `InstallInterfaceTemplate`（常量/属性/操作/暴露接口安装）、引用表 `GetRefTableOfV8{Name}`。
- **成员扩展属性（安装语义）**：`[NotEnumerable]` 使属性/操作安装 `v8::DontEnum`
  （不出现在 `for-in` / `Object.keys`）；`[LegacyUnforgeable]` 使属性/操作安装到
  **实例**（`embd::Dependence::kInstance`）并带 `v8::DontDelete` —— 成为每个实例
  不可删除的自有访问器/函数属性（不再上原型，按 Web IDL `[Unforgeable]` 语义）；
  两者可叠加。`[LegacyUnforgeable]` 只对非重载的普通成员有效：static/重载操作或
  static 属性上的声明会打印提示并被忽略。
- **命名/索引属性拦截器**：特殊操作 `getter` / `setter` / `deleter` 生成 V8 属性拦截器
  —— 属性键参数是字符串类型（`DOMString` 等）为 **named**、整型（`long`/`unsigned
  long` 等）为 **indexed**（与 json 工具链 `"handlers"` 条目的 `type: string/uint32`
  对应）。每个拦截器产出：`v8_{name}.h` 中 `V8{Class}` 的静态回调声明、`v8_{name}.cpp`
  中的回调定义（调用实现类按 json 约定手工提供的 `NamedGetter` / `IndexedGetter` /
  `NamedSetter` / `IndexedSetter` / `NamedDeleter` / `IndexedDeleter`，返回
  `absl::StatusOr`：错误或空值 → 回调返回 `v8::Intercepted::kNo` 走常规属性查找，
  成功 → `kYes`）、引用表条目、以及 `InstallInterfaceTemplate` 中
  `instance_object_template->SetHandler(...)` 的安装（`query`/`enumerator`/
  `definer`/`descriptor` 槽位无 Web IDL 语法，保持 `nullptr`）。
- **字典（dictionary）**：`v8_{name_lower}.h/.cpp` + `class V8{Name}`（字段：对象
  字段用生成类名 `cppgc::Member<V8X>` + 前置声明、依赖头在源文件）、JS 对象 ↔ C++ 的
  `Create`/`FillTemplateProperties`/`FillValues`/`Trace`。生成代码里的字典类型一律
  用生成类名（`ArgItem<V8X>` / `V8GetArgValue<V8X>` / 签名 `V8X*`），因此
  **手写实现也要用 `V8{Name}`**（原来的 `class {Name};` 前置声明会与真实类名冲突）。
- **联合类型（union）**：`typedef (A or B) Name;` 与直接写在成员上的匿名
  `(A or B)` → `v8_union_{a}_{b}.h/.cpp`（`V8Union{A}Or{B}` 联合类型类；typedef
  命名时另加 `using Name = ...` 别名），见下方"联合类型"一节。
- 未生成（跳过并提示）：`namespace`、`callback`、`includes`、typeref 常量、错误恢复节点；
  接口**骨架**（gen_cpp_source.py）仍不声明拦截方法——实现类里按 json 工具链约定
  补写 `NamedGetter` 等方法（参考 `src/core/test.h`）。

## 接口暴露（[Exposed=...] / [Global=...]）

IDL 扩展属性声明接口暴露关系，生成器自动收集并生成暴露代码（与 json 工具链的
`"Exposed"` 规则对应）：

```idl
[Global=Dao, Exposed=(Dao, Test)]   // 全局对象声明 + 暴露目标（字符串或列表）
interface Dao { ... };

[Exposed=Dao]                        // 暴露到名为 Dao 的接口上
interface Event { ... };
```

- **暴露目标 = 任意接口名**（不要求目标声明 `[Global=...]`）；
- `[Global=Name]` 标记全局对象（收集到 `__global_names__`，供识别）；
- 目标接口生成时自动产出：`{Type}ExposedConstructCallback`、
  `exposedConstructs[]` 配置、`embd::InstallExposedConstructs(...)` 及依赖头；
- **`[LegacyNoInterfaceObject]` 接口没有构造函数，其 `[Exposed=...]` 失效**
  （不作为暴露源收集）。

## 联合类型（union）

```idl
typedef (Request or USVString) HeadersInit;   // typedef 命名的 union
void testUnion((Request or ResultOptional) option);   // 直接写在成员上的匿名 union
```

两种写法都生成**与 dictionary 同样布局的两个文件**（每个 union 类型一份，
文件名/类名只由成员类型推导，与 Chromium 的 `v8_union_*` 命名一致）：

| 生成物 | 内容 |
|---|---|
| `v8_union_request_usvstring.h` | `class V8UnionRequestOrUSVString final : public embd::UnionBase` + `ContentType` 枚举 + 成员访问器 +（typedef 命名时）`using HeadersInit = V8UnionRequestOrUSVString;` |
| `v8_union_request_usvstring.cpp` | `Create()`（Web IDL 联合类型转换算法）、`Check()`、构造函数/`Set`、`ToV8()`、`Trace()`、`Clear()` |

- **命名**：类名 `V8Union{A}Or{B}`（可空时追加 `OrNull`）、文件名
  `v8_union_{a}_{b}`（成员名小写、`_` 连接）：`(Request or USVString)` →
  `v8_union_request_usvstring.h/.cpp`，`(Request or ResultOptional)` →
  `v8_union_request_resultoptional.h/.cpp`；成员访问器 `Is{A}()` / `GetAs{A}()` /
  `Set(...)`、存储 `member_{a}_`（对象成员 `cppgc::Member<T>`，值成员直接存值）。
- **typedef 与匿名写法同一个 union**：类名/文件名不含 typedef 名字，因此
  `typedef (A or B) Name;` 与别处的 `(A or B)` 生成同一个类/文件；typedef 别名
  （可能有多个，如 `typedef (A or B) X; typedef (A or B) Y;`）按名字排序写进该
  头文件。C++ 侧参数类型是**别名**（`Name`，接口实现按 `Name*` 接收）或**类名**
  （匿名写法：`V8Union{A}Or{B}*`）。
- **成员类型**：接口（`V8X::HasInstance` + `ToWrappableUnsafe`）、字典
  （`IsObject()` + `V8GetArgValue<T>`）、另一个 union 别名、字符串、数值/布尔、
  `undefined`、`object`、`sequence<T>` / `FrozenArray<T>`（`std::vector<T>`）、
  `null`（可空）。`record`/`Promise`/`ObservableArray` 等本工具链尚无对应 C++ 类型的
  成员退化为 `embd::ScriptValue`（保留 `IsObject()` / `IsArray()` 检查）。
- **转换算法**：`Create()` 按 `https://webidl.spec.whatwg.org/#es-union` 的分支顺序派发
  —— `undefined` → `null` → 接口（**更派生者优先**，按 `interface_name_map.json` 的
  `parent` 计算继承深度）→ 数组 → 字典/对象 → 布尔 → 数值 → 字符串/`any` 兜底；
  字符串/`any` 能接受任何值，因此排在最后且**无条件**转换。没有兜底成员时，
  `Create(v8_value, exception_state)` 抛 `TypeError`（`ThrowTypeErrorNotOfType`）
  并返回 `nullptr`。
- **嵌套/重复成员**：嵌套 union 展开（`((A or B) or C)` → `(A or B or C)`）、
  重复成员去重；成员可空（`A?`）与 union 本身可空（`(A or B)?`）都生成 `kNull` 成员。
- **在绑定里使用**（`type_map` 把 union 类型映射成生成类名/typedef 别名）：
  参数检查 `embd::ArgItem<Name>`（`UnionBase` concept 重载 → 调用生成的 `Check()`）、
  可空参数 `embd::NullableArgItem<Name>`、参数转换 `embd::V8GetArgValue<Name>`
  （返回联合类型指针）、返回值 `embd::V8SetReturnValue(info, ptr)`（空指针 →
  JS `null`）、`ToV8Traits<Name>`（字典字段 / `sequence<Name>` 元素）；字典里的
  union 字段是 `cppgc::Member<V8Union...>`（生成类名 + 前置声明，依赖头在源文件）。
  运行时支持见 `src/embedder/check_argument.h`、`v8_get_set_value.h`、
  `v8_traits.h`（`ToV8Traits`）——`V8Union...` 只依赖 `embd::UnionBase` 这一个
  concept，新增 union 类型不需要改 embedder。
- **interface_name_map.json**：union typedef 以 **typedef 名**为键，匿名 union 以
  **类名**为键（多一个 `"anonymous": true` 标记，避免被当成 typedef 别名）：
  `{"type": "v8_union", "file_name": "v8_union_request_resultoptional",
  "class_name": "V8UnionRequestOrResultOptional"}`（`file_name` 已含 `v8_` 前缀），
  xmake 规则据此把生成的 `v8_union_*.cpp` 加入编译（同一 union 的多个条目按路径去重）。
  映射结构变化时 `__generator_version__` 递增，旧缓存自动重建。
- **测试**：`gen_cpp_binding_union_test.py`（命名 / 成员种类 / 派发顺序 / 可空 /
  别名合并 / 匿名 union / 接口与字典的衔接 / name map 与端到端生成）。
- **限制**：成员里的 typeref 按 `interface_name_map.json` 判定种类，非 union 的
  typedef / 枚举别名没有映射项，会按接口处理（当前 `.webidl` 里没有这类用法）；
  `record`/`Promise` 成员按上文退化为 `embd::ScriptValue`。

```bash
python -m unittest gen_cpp_binding_union_test -v
```

## Web IDL 类型 → C++ 类型（type_map.py）

`type_map.py` 采用 json 工具链同款**字符串驱动**映射（`IDL_CPP_MAP` + `get_type_cpp`），
并在此基础上提供 `TypeNode` 辅助（`GetTypeCpp` / `IsBaseType` / `CollectDependencies`）：

| Web IDL | C++ |
|---|---|
| `boolean` / `byte` / `octet` | `bool` / `int8_t` / `uint8_t` |
| `short` / `unsigned short` | `int16_t` / `uint16_t` |
| `long` / `unsigned long` | `int32_t` / `uint32_t` |
| `long long` / `unsigned long long` | `int64_t` / `uint64_t` |
| `float` / `double` | `float` / `double` |
| `string`（typeref）/ `DOMString` / `ByteString` / `USVString` | `embd::String` |
| `any` / `object` / `undefined` / `void` / `null` | `embd::ScriptValue` / `embd::ScriptObject` / `embd::JSUndefined` / `void` / `std::nullptr_t` |
| `T`（其他接口） | `T`（对象字段在字典中包 `cppgc::Member<T>`） |
| `T`（字典 dictionary） | `V8T`（生成的字典类，文件 `v8_{t_lower}.h`；对象字段包 `cppgc::Member<V8T>`） |
| `sequence<T>` / `FrozenArray<T>` | `std::vector<T>`（对象元素为 `T*`） |
| `Promise<T>` | `embd::ScriptPromise<T>` |
| `record<K, V>` | `std::vector<std::pair<embd::String, V>>` |
| 联合类型 `(A or B)`（typedef 命名的与匿名的） | `V8Union{A}Or{B}`（生成的联合类型类，见"联合类型"一节；typedef 命名时另有 `using Name = ...` 别名可用） |
| 可空 `?`（`DOMString?` / `Foo?` / `(A or B)?`） | 保持原类型（对象/接口/字典/union 本身就是指针，null → `nullptr`） |

### 可空类型（`?`）的绑定行为

`?` 不改变 C++ 类型，但生成的 V8 桥接代码会消费 `TypeNode.nullable` 信息
（与 json 工具链的 `string?` 行为一致）：

- **参数 / 属性值**：可空字符串（`DOMString?`/`ByteString?`/`USVString?`）与
  对象/接口/字典/回调类型（`Foo?`）的参数检查使用 `embd::NullableArgItem`
  —— JS `null`/`undefined` 合法，转换层把 null 转成 `embd::String` 的 Null 态
  或空指针（`nullptr`），供 C++ 实现读取；
- **返回值**：可空字符串返回值以 `embd::V8ReturnValue::kNullable` 设置，
  使 `embd::String` 的 Null 态转成 JS `null`；对象/接口类型本身是指针
  （`nullptr` → JS `null`），无需标记；
- **数值/复合类型在 C++ 侧没有 null 表示**：`?` 不改变其参数检查与返回设置
  （JS `null` 仍按类型错误抛 `TypeError`）。

对应 embedder 运行时见 `src/embedder/check_argument.h` 与
`src/embedder/v8_get_set_value.h`；生成器行为测试见
`gen_cpp_binding_nullable_test.py`。

## 接口信息缓存（interface_name_map.json）

`--gen-info-file` 生成的 `interface_name_map.json` 除接口名 → 文件信息映射外，还包含
保留键（普通接口名不会使用 `__` 前缀）：

| 键 | 内容 |
|---|---|
| `__interface_names__` | 全部接口名集合（用于 v8_ 依赖头判断） |
| `__global_names__` | 全局对象 `{环境名: 接口名}`（`[Global=...]`） |
| `__exposed_constructs__` | 暴露关系 `{目标接口名: [[接口名, class_name], ...]}` |
| `__files__` | 参与收集的 `.idl` 文件快照 `{相对路径: mtime}` |

各 `v8_interface` 映射项除 `type/file_name/class_name/iface_name` 外还带
`parent`（父接口名，`: Parent` 继承关系的来源）以及自动分配的 `tag` /
`max_subclass_tag`（见"tag 自动分配"一节），供单文件生成时直接使用。

`v8_dictionary`（dictionary）与 `v8_union`（联合类型）映射项的 `file_name` / `class_name`
就是生成文件名与类名，两者都带前缀：dictionary `ResultOptional` →
`{"file_name": "v8_result_optional", "class_name": "V8ResultOptional"}`；
union 是完整的 `v8_union_{成员名}`（已含 `v8_` 前缀，见"联合类型"一节）。
union typedef 以 typedef 名为键，匿名 union（成员上的 `(A or B)`）以类名为键并带
`"anonymous": true` 标记；两者都在 `build_name_map()` 的第二遍登记（全部接口/字典
登记完成之后），且只依赖成员类型推导，不依赖成员种类，因此登记顺序无关紧要。

缓存失效检测基于**文件快照对比**（新增 / 修改 / **删除** 任一 `.idl` 文件都会改变
快照，触发缓存重建）**＋生成器版本**（`__generator_version__`：映射结构变化时递增，
避免 `.idl` 未变而生成器升级后缓存停留在旧结构，例如缺匿名 union 条目）。
旧格式缓存（无保留键、版本不符，或 `v8_interface` 项缺少
`parent`/`tag`/`max_subclass_tag`）自动重建。
单文件生成时通过 `load_interface_info()` 读取缓存，无需重新解析全部 `.idl`。

## tag 自动分配（kThisTag / kMaxSubclassTag）

每个接口绑定类（`V8{Name}`）在 V8 cppgc 堆上占有一个 `v8::CppHeapPointerTag`
（`kThisTag`），并声明覆盖自身及全部子孙的 tag 区间
`[kThisTag, kMaxSubclassTag]`（`kTagRange`）。V8 解包
（`v8::Object::Unwrap` → `ToWrappableUnsafe`）用该区间校验对象类型，因此 tag
必须与接口继承关系一致：父接口区间覆盖全部子孙、各接口区间互不重叠。

生成 `v8_{name}.h` 时，`kThisTag` / `kMaxSubclassTag` **按接口继承关系自动生成**，
无需（也不应）手工指定：

- `build_name_map`（`--gen-info-file`）解析全部 `.idl`/`.webidl` 后，按**接口继承
  森林**做一次 DFS 前序遍历（根与兄弟节点都按接口名排序），第 n 个访问到的接口
  `tag = n + 256`（0..255 预留给 embedder / 手工类）；
- `max_subclass_tag` = 子树（含自身）内最大 tag；
- 结果写入 `interface_name_map.json`（各接口的 `parent`/`tag`/`max_subclass_tag`
  字段），单文件生成时从缓存读取，保证所有文件编号一致。

> 与 json 工具链使用同一套算法与排序，因此同名的 `.webidl` / `.json` 接口
> （继承关系相同）生成完全相同的 tag；新增/删除接口后任一文件变更都会让
> 缓存重建并整体重新分配，编号自动保持一致。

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
python idl_ast.py <file.idl> --dump

# 写出两种格式（<name>.idl.json 与 <name>_ast.py）
python idl_ast.py <file.idl> --json-dir . --py-dir .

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
iface.name / iface.class_name / iface.partial / iface.mixin / iface.inherit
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

> `class_name` 成员：接口级 `[ImplementedAs=xxx]` 扩展属性指定 C++ 类名，
> 缺省回退到接口名。

**信息不遗漏**：每个节点同时保留原始数据 —— `raw_name`/`raw_value`/`raw_value_type`
（解析器产出的 NAME/VALUE/TYPE 属性原文）、`props`（全部其余属性，含位置信息与诊断）、
`children`（全部子节点、保序）。成员属性只是这些原始数据的类型化视图，因此任何时刻
都可无损还原整棵树或序列化为 JSON；`idl_ast_test.py` 的 `testNoDataLoss` 逐节点并行
比对原始解析树与模型，证明属性与子节点一个不丢。

`ast_to_py_source(node)` 把整棵树渲染成可执行 Python 源码
（模块级 `AST = FileNode(...)`，导入即用），
`idl_node_to_ast()` / `json_to_ast()` 可从解析器 AST 或 JSON 重建同样模型。

### 完整性保障

- `NODE_CLASSES` 注册表覆盖解析器全部产生式；`--check` 静态扫描
  `idl_parser.py` 中的 `BuildProduction`/`BuildNamed`/`BuildSpecialComment`/
  `cls = '...'` 调用，发现未注册节点种类即报错；
- `idl_ast_test.py` 对全部语料（`idl_parser/test_parser/*.idl`）验证：
  转换无未知节点、JSON 往返一致、py 源码可编译且求值结果与模型完全相等、
  语义访问器自包含内联断言。

```bash
# 运行测试（需工具目录在 PYTHONPATH 上，以解析 ply）
set PYTHONPATH=%CD%
python idl_ast_test.py -v

# 运行解析器自带测试
python idl_parser\run_tests.py
```

## xmake 集成

`src/tools/xmake.lua` 的 `webidl.cxx` 规则（`src/core`、`src/addon` 等目标通过
`add_rules("webidl.cxx", { cxx_namespace = ... })` 启用）在 `on_prepare_files`
阶段自动生成到 `{target:autogendir()}/rules/v8/webidl`（该目录同时加入
`includedirs`）：

- 先执行 `gen_cpp_binding.py --gen-info-file` 收集全部接口信息（脚本或任一
  `.webidl` 变更时重建；状态记录在 `{target:dependir()}/webidl/build_script.dat`）；
- 对每个 `.webidl` 增量生成：该文件 mtime 变化**或生成脚本（`gen_cpp_binding.py` /
  `code_template.py` / `type_map.py` / `utils.py`）更新**时重新生成（生成逻辑变化后
  旧产物可能缺少新文件，如新增的 `v8_union_*.h/.cpp`）；
- 生成的源文件按 `interface_name_map.json` 的 `type` 加入编译目标：
  `v8_interface` → `v8_{file_name}.h/.cpp`、`v8_dictionary` → `{file_name}.h/.cpp`、
  `v8_union` → `{file_name}.h/.cpp`（`file_name` 已含 `v8_` 前缀；同一 union 的
  多个 typedef 别名指向同一路径，按路径去重只加入一次）。

```bash
xmake build webcore
```
