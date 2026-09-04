# embedder 模块使用文档

`embedder` 是 DaoWeb 的 **V8 嵌入层**，位于「原生 C++ Web 对象」与「V8 JavaScript 引擎」之间。它提供了把任意 C++ 类暴露给 JS 所需的全部基础设施：对象生命周期（cppgc/Oilpan）、JS ↔ C++ 值转换、参数类型检查、异常处理、Promise、模板安装、任务调度、Inspector 调试等。

> 命名空间：所有 embedder 组件位于 `embd::`。
> 依赖：`base` + `run_loop`（Addon 模式下额外链接 Node）。

---

## 1. 分层架构与角色

每个 Web 接口由两部分组成：

```
┌───────────────────────┐      ┌──────────────────────────┐      ┌─────────┐
│  接口类 (C++)          │      │  V8 桥接层 (生成代码)      │      │  JS     │
│  e.g. dweb::Headers    │◄────►│  e.g. dweb::V8Headers    │◄────►│  Headers│
│  继承 ScriptWrappable  │      │  继承 V8InterfaceBridge  │      │  (运行时)│
└───────────────────────┘      └──────────────────────────┘      └─────────┘
        ▲ 手写业务逻辑                  ▲ 由 json_gen_cpp 自动生成
```

- **接口类（手写）**：继承 `embd::ScriptWrappable`（或 `embd::CallbackFunctionBase` / `embd::DictionaryBase`），实现具体业务（`GetXxx()`、`SetXxx()`、方法体）。
- **V8 桥接层（生成）**：`v8_{name}.h/.cpp`，负责 JS ↔ C++ 参数转换、异常处理、模板安装。由 `src/tools/json_gen_cpp/gen_json_binding.py` 从 JSON 接口定义生成（详见 `src/tools/json_gen_cpp/README.md`）。
- 桥接层通过 `embd::V8InterfaceBridge<V8T, T>` 与接口类互转。

**关键约定**：接口类的 `wrapper_type_info_` 静态成员**定义在生成的 `.cpp` 中**（`const embd::WrapperTypeInfo& dweb::Headers::wrapper_type_info_{V8Headers::wrapper_type_info_};`）。因此**必须先运行代码生成**再编译，或依赖构建时增量生成。

---

## 2. 快速上手：定义一个 Web 接口

以 `Headers` 为例，完整流程如下。

### 2.1 编写 JSON 接口定义（`src/core/fetch/headers.json`）

```json5
{
  "namespace": "dweb",
  "interface": {
    "name": "Headers",
    "parent": null,          // v8::CppHeapPointerTag 的 tag/max_subclass_tag 由生成器按继承关系自动分配
    "SymbolIterator": true,
  },
  "constructor": { "args": [ "optional any" ] },
  "operations": [
    { "name": "append", "args": [ "string", "string" ], "return": null },
    { "name": "get",    "args": [ "string" ], "return": "string" },
    { "name": "has",    "args": [ "string" ], "return": "boolean" },
  ],
}
```

### 2.2 编写 C++ 接口类（`src/core/fetch/headers.h`）

```cpp
#include "embedder/script_wrappable.h"

namespace dweb {

class BASE_EXPORT Headers : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();               // 声明 GetWrapperTypeInfo + 静态 wrapper_type_info_
 public:
  Headers();
  static Headers* Create();               // 静态工厂（构造回调使用）
  void Append(const embd::String& name, const embd::String& value);
  embd::String Get(const embd::String& name) const;
  bool Has(const embd::String& name) const;
  void Trace(cppgc::Visitor* visitor) const override;  // GC 追踪，可选
 private:
  // ... 成员
};

}  // namespace dweb
```

### 2.3 构建（自动生成桥接层）

```powershell
xmake f -y -m debug --node_dir="C:/Users/.../.cmake-js/node-x64/v24.16.0"
xmake build addon
```

`xmake` 在 `on_config` 阶段调用 `gen_json_binding.py`，把 `headers.json` 生成到 `build/gen/v8_bindings/v8_headers.h/.cpp` 并加入编译。修改 JSON 或生成脚本后会自动增量重生成。

### 2.4 暴露到 JS

在需要的地方安装构造函数/原型。例如 `window` 的 `fetch` 通过 JSON 的 `operations` 声明后自动安装；`addon` 的 `Isolate`/`Context` 句柄同样由 JSON 驱动。桥接层的模板安装函数为 `V8Xxx::InstallInterfaceTemplate` 与 `InstallContextDependentProperties`，由 `WrapperTypeInfo::install_interface_template_func` 指向。

---

## 3. 核心组件详解

### 3.1 `ScriptWrappable` —— 所有 Web 对象的基类

`src/embedder/script_wrappable.h`

继承自 `cppgc::GarbageCollected<ScriptWrappable>`（V8 Oilpan/C++ GC 管理对象），同时实现 `cppgc::NameProvider`（提供 `GetHumanReadableName()`）。

**定义宏**：

```cpp
#define DEFINE_WRAPPERTYPEINFO()  // 生成 GetWrapperTypeInfo() / GetStaticWrapperTypeInfo() 声明 + 静态成员声明
```

**对象创建**（二选一）：

```cpp
// 在当前线程的 cppgc 堆分配（推荐，无需 isolate）
T* obj = embd::MakeThreadCppgcObject<T>(args...);

// 在指定 isolate 的 cpp heap 分配
T* obj = embd::MakeIsolateCppgcObject<T>(isolate, args...);
```

**wrapper 关联（核心机制）**：C++ 对象 ↔ JS 包装对象 一一对应。

```cpp
// 构造回调里把 JS 对象与 C++ 对象绑定
receiver->AssociateWithWrapper(isolate, v8_receiver);

// 反向：从 C++ 对象拿到 JS 包装对象
v8::Local<v8::Object> js_obj = wrappable->ToV8(isolate);   // 或 ToV8(ScriptState*)
v8::Local<v8::Object> js_obj = wrappable->V8Object(isolate);

// 桥接层侧：从 JS 对象解出 C++ 对象（见 §6）
T* impl = V8T::ToWrappableUnsafe(isolate, js_obj);
```

内部持有 `v8::TracedReference<v8::Object> wrapper_`（被 cppgc 追踪），以及 `memory_`（用于 JS 扩展属性，通过 `GetMemory/GetValue/SetValue/ResetMemory` 访问）。

**GC 追踪**：子类按需重写 `Trace(cppgc::Visitor*)`，对持有 `cppgc::Member<T>` / `ScriptValue` 等字段调用 `visitor->Trace(...)`。

**要点**：`ScriptWrappable` 禁止拷贝/赋值；析构为虚函数。

---

### 3.2 `WrapperTypeInfo` —— 接口类型元数据

`src/embedder/wrapper_type_info.h`

描述一个 Web 接口的全部 V8 元信息，是桥接层与运行时（`HasInstance`、解包）的核心。

```cpp
struct WrapperTypeInfo final {
  uint16_t cpp_gc_embedder;                    // kCppGCEmbedderID（ADDON 模式 0x90de，否则 1）
  InstallInterfaceTemplateFuncType install_interface_template_func;  // 模板安装函数
  InstallContextDependentPropertiesFuncType install_context_dependent_props_func;
  const char* interface_name;                  // "Headers"
  const WrapperTypeInfo* parent_class;         // 父接口
  v8::CppHeapPointerTag this_tag;              // 自身 tag
  v8::CppHeapPointerTag max_subclass_tag;      // 子树最大 tag
  v8::CppHeapPointerTagRange tag_range;        // [this_tag, max_subclass_tag]
  // 位字段：wrapper_type_prototype / wrapper_class_id / active_script_wrappable_inheritance / idl_definition_kind
};
```

- **tag 分配**：对接口继承森林做 DFS 前序编号（同层按接口名排序），`tag = DFS 序号 + 256`，`max_subclass_tag` 为子树最大 tag。范围必须连续且父子区间互不重叠，V8 解包（`v8::Object::Unwrap`）依赖该范围做类型校验。该分配由绑定生成器自动完成（`src/tools/idl_gen_cpp` 与 `json_gen_cpp` 的 `gen_cpp_binding.py`），各接口的 `parent` 声明正确即可，无需手工填 tag。
- **模板获取**：

```cpp
v8::Local<v8::FunctionTemplate>  ft = info->GetV8FunctionTemplate(isolate);   // 构造函数模板
v8::Local<v8::ObjectTemplate>    pt = info->GetV8PrototypeTemplate(isolate);  // 原型模板
v8::Local<v8::ObjectTemplate>    it = info->GetV8InstanceTemplate(isolate);   // 实例模板
```

- **判断**：`info->IsSubclass(other)`、`info->SupportsDroppingWrapper()`、`info->IsActiveScriptWrappable()`。
- 定义位置：`static const embd::WrapperTypeInfo wrapper_type_info_;` 在**生成的 `v8_{name}.cpp`** 中初始化（见 §1）。
- 常量：`kV8DOMWrapperTypeIndex=0`、`kV8DOMWrapperObjectIndex=1`（旧版 V8 内部字段索引）、`kV8DefaultWrapperInternalFieldCount=2`。

---

### 3.3 `ScriptState` —— 执行环境（Realm）

`src/embedder/script_state.h`

每个 V8 `Context` 对应一个 `ScriptState`，是「拿到 isolate/context 后做任何事」的起点。

**获取方式**：

```cpp
// 当前正在执行的 realm（在回调里最常用）
ScriptState* ss = embd::ScriptState::ForCurrentRealm(info.GetIsolate());
// 从某个对象推断其创建时所属的 realm
ScriptState* ss = embd::ScriptState::ForRelevantRealm(isolate, some_object);
// 从显式 context 获取（必存在）
ScriptState* ss = embd::ScriptState::From(isolate, context);
// 安全版：可能不存在（用于 embedder data 未安装的 context）
ScriptState* ss = embd::ScriptState::MaybeFrom(isolate, context);
// 新建（配合 v8::Context::New 之后调用）
ScriptState* ss = embd::ScriptState::Create(context);
```

**作用域**：在进入 JS 或操作 V8 句柄前使用，内部会 Enter/Exit context 并建立 HandleScope。

```cpp
{
  embd::ScriptState::Scope scope{script_state};   // 普通：HandleScope + Context::Enter
  // ... 使用 v8::Local 句柄
}   // 退出

// 需要把句柄逃逸出作用域时：
embd::ScriptState::EscapableScope esc{script_state};
v8::Local<v8::Value> out = esc.Escape(local_value);
```

**常用访问器**：`GetIsolate()`、`GetContext()`、`ContextIsValid()`、`PerContextData()`、`DetachGlobalObject()`、`DisposePerContextData()`。

---

### 3.4 `ScriptValue` / `ScriptObject` —— JS 值的安全封装

`src/embedder/script_value.h`

用 `v8::TracedReference<v8::Value>` 持有 JS 值，生命周期受 cppgc 追踪，可安全跨函数传递/存储。

```cpp
embd::ScriptValue v{isolate, some_v8_value};        // 构造
embd::ScriptValue v{script_state, some_v8_value};   // 构造
embd::ScriptValue nv = embd::ScriptValue::CreateNull(isolate);

// 从原生对象包装
embd::ScriptValue sv = embd::ScriptValue::From(script_state, wrappable_ptr);

v.IsEmpty() / v.Clear() / v.IsFunction() / v.IsNull() / v.IsUndefined() / v.IsObject();
v8::Local<v8::Value> raw = v.V8Value();          // 取回 V8 值
embd::String s; v.ToString(s);                    // 转字符串
```

`ScriptObject` 是 `ScriptValue` 的"仅对象/空"变体，保证持有的是对象：

```cpp
embd::ScriptObject so{isolate, obj};        // BT_CHECK 必须是 object 或 null
v8::Local<v8::Object> o = so.V8Object();
embd::ScriptObject null_so = embd::ScriptObject::CreateNull(isolate);
```

二者都提供 `Trace()`，作为类成员时应在 `Trace()` 中追踪。

---

### 3.5 `ScriptPromise<T>` / `ScriptPromiseResolver<T>` —— 异步结果

`src/embedder/script_promise.h` / `script_promise_resolver_base.h`

**返回 Promise（只读侧）**：

```cpp
embd::ScriptPromise<Response> FetchImpl::FetchPromise(ScriptState* ss, ...) {
  // ① 从已有 Promise 包装
  return embd::ScriptPromise<Response>::FromV8Promise(isolate, promise);
  // ② 把任意值包成已 resolve 的 Promise
  return embd::ScriptPromise<Response>::FromV8Value(ss, value);
  // ③ 返回 rejected Promise
  return embd::ScriptPromise<Response>::Reject(ss, error_value);
}
```

**创建/解决 Promise（写侧）**：

```cpp
// 创建 resolver
auto* resolver = embd::MakeThreadCppgcObject<
    embd::ScriptPromiseResolver<Response>>(script_state);

v8::Local<v8::Promise> js_promise = resolver->V8Promise();  // 立即返回给 JS

// 稍后在回调/任务里解决（线程安全的关键：WrapCallbackInScriptScope 会在进入回调时自动建立 ScriptState::Scope）
resolver->Resolve(response_ptr);          // 可传任意 ToV8Traits 支持的类型
resolver->Reject(error_value);
// resolver->Reject("error msg"); / Reject(ScriptWrappable*) / Reject(bool) ...
```

**异步回调包装**：避免在回调里手动进入 context：

```cpp
base::Callback<void()> cb = resolver->WrapCallbackInScriptScope(
    [](embd::ScriptPromiseResolver<Response>* r) {
      r->Resolve(BuildResponse());
    });
// 把 cb 投递到线程池 / task_runner，完成后自动在正确 realm 执行并 resolve
```

**生命周期**：`ScriptPromiseResolver` 继承 `ScriptPromiseResolverBase`（cppgc 对象），状态机 `kPending → kResolving/kRejecting → kDone`，resolve/reject 只允许一次，重复调用被忽略。`MarkAsHandled()`/`MarkAsSilent()` 可抑制 unhandled rejection 告警。

---

### 3.6 `CallbackFunctionBase` —— 包装 JS 回调函数

`src/embedder/callback_function_base.h`

把传入的 JS 函数包装为 C++ 对象（cppgc），携带调用方/相关 realm 信息，可安全调用。

```cpp
class MyCallback : public embd::CallbackFunctionBase {
 public:
  explicit MyCallback(v8::Local<v8::Object> fn) : CallbackFunctionBase(fn) {}
};
// 子类构造函数必须唯一，且参数为 v8::Local<v8::Object>（生成器约束）
```

**调用**：

```cpp
callback->Call(recv, args);                       // args: vector<v8::Local<v8::Value>>
callback->Call(recv, script_value_args);          // args: vector<embd::ScriptValue>
callback->IsConstructor(); / callback->CanCallable();
callback->CallbackObject();                       // 取回 v8::Local<v8::Object>
callback->CallbackRelevantScriptState();          // 相关 realm
callback->IncumbentScriptState();                 // 调用方 realm
```

参数转换：`V8GetArgValue<MyCallback>(info, info[0])` 会把 JS 函数包装成 `MakeThreadCppgcObject<MyCallback>` 对象。

---

### 3.7 `DictionaryBase` —— 字典对象（IDL dictionary）

`src/embedder/dictionary_base.h`

用于序列化/反序列化 JS 普通对象 ↔ C++ 结构（对应 JSON 接口里的 `structs`）。

子类需实现：
- `TemplateKey()`：字典模板缓存键
- `FillTemplateProperties()`：声明属性名列表
- `FillValues()`：把 C++ 字段填充进 `v8::DictionaryTemplate`

由生成器（`gen_cpp_source.py`）自动产出子类骨架。`ToV8(ScriptState*)` 用于转回 JS 对象；从 JS 对象创建用 `T::Create(ScriptState*, v8::Local<v8::Value>)`。

---

## 4. 参数与返回值转换（核心模板）

### 4.1 `ArgItem<T>` —— 参数类型检查

`src/embedder/check_argument.h`

为每种 C++ 类型提供 `Check(isolate, value) -> bool` 与 `Error(index) -> String`。支持的特化（均为"JS 类型 → C++ 类型"）：

| JS 类型 | C++ 类型 | 检查方式 |
|--------|---------|---------|
| any | `embd::JSAny` / `v8::Value` / `embd::ScriptValue` | 恒真 |
| object | `embd::JSObject` / `v8::Object` | `IsObject()` |
| function | `embd::JSFunction` / `v8::Function` | `IsCallable()` |
| string | `embd::JSString` / `v8::String` / `embd::String` | `IsString()` |
| symbol | `embd::JSSymbol` / `v8::Symbol` | `IsSymbol()` |
| boolean | `embd::JSBoolean` / `v8::Boolean` / `bool` | `IsBoolean()` |
| null | `embd::JSNull` / `std::nullptr_t` | `IsNull()` |
| undefined | `embd::JSUndefined` | `IsUndefined()` |
| number/double | `embd::JSNumber`/`JSDouble` / `v8::Number` / `double` | `IsNumber()` |
| int16/32 / uint16/32 | `JSInt16/JSInt32/JSUint16/JSUint32` / `int16_t`…`uint32_t` / `v8::Int32`… | `IsInt32()/IsUint32()` |
| int64 / uint64 | `JSInt64/JSUint64` / `int64_t` / `uint64_t` | `IsBigInt()/IsInt32()` |
| array | `JSArray<T>` / `v8::Array` / `std::vector<T>` | `IsArray()` |
| 接口/回调/字典 | 任意 `ScriptWrappable`/`CallbackFunctionBase`/`DictionaryBase` 子类 | `V8PerIsolateData::HasInstance`（wrapper 类型检查）/ 可调用 / `IsObject()` |

**组合检查函数**（生成代码中自动使用）：

```cpp
// 全部必选参数（数量不足抛 "Missing required argument."）
embd::CheckRequireArgs<embd::ArgItem<embd::String>, embd::ArgItem<uint32_t>>(info);

// 可选参数（从第 I 个开始，逐一检查）
embd::CheckOptionArg<0, embd::ArgItem<embd::ScriptValue>>(info);
embd::CheckOptionArgs<embd::ArgItem<A>, embd::ArgItem<B>>(info);
```

检查失败时自动抛出 `TypeError`（消息来自 `ArgItem<T>::Error(i)`）并 `return`。

**可空类型参数**（Web IDL `?`，如 `DOMString?` / `Foo?`）：生成代码使用
`embd::NullableArgItem<T>` 代替 `ArgItem<T>` —— JS `null`/`undefined` 也合法，
随后由 `V8GetArgValue<T>` 转成 T 的"空值"（`embd::String` 的 Null 态 /
指针 `nullptr`）。仅对 C++ 边界能表达 null 的类型使用（字符串与对象/接口/
字典/回调类型）；数值等类型没有 null 表示，仍走严格 `ArgItem<T>`。

### 4.2 `V8GetArgValue<T>` —— JS → C++

`src/embedder/v8_get_set_value.h`

```cpp
embd::String    s  = embd::V8GetArgValue<embd::String>(info, info[0]);
uint32_t        n  = embd::V8GetArgValue<uint32_t>(info, info[1]);
bool            b  = embd::V8GetArgValue<bool>(info, info[2]);
MyWrappable*    w  = embd::V8GetArgValue<MyWrappable>(info, info[3]);   // null/undefined → nullptr
embd::ScriptValue v = embd::V8GetArgValue<embd::ScriptValue>(info, info[4]);
MyCallback*     cb = embd::V8GetArgValue<MyCallback>(info, info[5]);
```

### 4.3 `V8SetReturnValue` —— C++ → JS

```cpp
embd::V8SetReturnValue(info, wrappable_ptr);        // ScriptWrappable*；nullptr → JS null
embd::V8SetReturnValue(info, callback_ptr);         // CallbackFunctionBase*
embd::V8SetReturnValue(info, dictionary_ptr);       // DictionaryBase*
embd::V8SetReturnValue(info, promise);              // ScriptPromise<T> → Promise
embd::V8SetReturnValue(info, script_value);         // ScriptValue
embd::V8SetReturnValue(info, string);               // embd::String；空 → 空串
embd::V8SetReturnValue(info, string, embd::V8ReturnValue::kNullable);  // 可空
embd::V8SetReturnValue(info, number);               // 各种整数/浮点
embd::V8SetReturnValue(info, v8::Local<v8::Value>); // 原样返回
```

`V8ReturnValue` 还提供标记枚举：`kNullable`、`kNonNullable`、`kMaybeCrossOrigin`、`kInterfaceObject`、`kNamespaceObject`，用于选择不同转换策略。

### 4.4 `ToV8Traits<T>` —— 统一转 V8（Promise/内部使用）

`src/embedder/v8_traits.h`

`ToV8Traits<JSType>::ToV8(script_state, value)` 把任意 C++ 值转成 `v8::Local<v8::Value>`。支持：`JSUndefined/JSNull/JSBoolean/JSString/JSNumber` 及对应原生类型、`JSObject/JSFunction`（对象、`ScriptWrappable*`、`CallbackFunctionBase*`、`DictionaryBase*`）、`std::vector<T>` 等。`ScriptPromiseResolverBase::ResolveOrReject` 内部依赖它，因此 **resolve 时可传任意上述类型**。

---

## 5. 字符串工具

`src/embedder/emb_string.h`、`v8_binding.h`

### 5.1 `embd::String`

三态字符串（`Null / Empty / NonEmpty`），在边界（null 与空串语义不同，例如 DOM 属性）区分。提供 `IsNull()/IsEmpty()/HasContent()`、`data()/c_str()/length()`、`String::Number(42)`、字符串拼接、隐式转 `std::string`/`std::string_view`。

`String16 = std::u16string`。

### 5.2 字符串 → V8

```cpp
embd::V8String(isolate, "literal");        // 普通字符串
embd::V8String(isolate, embd_string);      // embd::String
embd::V8AtomicString(isolate, "name");     // 原子/内部化字符串（属性名，更快）
embd::MakeExternalString(isolate, embd_string);   // 外部资源字符串（避免拷贝）
embd::MakeExternalString16(isolate, str16);
```

> 属性名/枚举类字符串请使用 `V8AtomicString`，可显著降低比较开销。

---

## 6. 桥接层与解包

`src/embedder/v8_interface_bridge.h`

生成代码中的 `V8Xxx` 都继承：

```cpp
template <class V8T, class T>   // V8T = V8Headers, T = Headers
class V8InterfaceBridge {
  static T* ToWrappable(v8::Isolate*, v8::Local<v8::Value>);        // 带类型检查，非实例返回 nullptr
  static T* ToWrappableUnsafe(v8::Isolate*, v8::Local<v8::Object>); // 不带检查
  static T* ToImpl(v8::Local<v8::Object>);                          // 等价 unsafe
  static T* ToImplWithTypeCheck(v8::Isolate*, v8::Local<v8::Value>);
  static bool HasInstance(v8::Isolate*, v8::Local<v8::Value>);      // 委托 V8PerIsolateData
};
```

解包实现：V8 ≥ 13 用 `v8::Object::Unwrap<ScriptWrappable>(isolate, obj, tag_range)`；旧版本用内部字段 `kV8DOMWrapperObjectIndex`。

手工代码中也可直接用 `embd::ToWrappableUnsafe<T>(isolate, obj)`（见 `fetch_impl.cpp`）。

---

## 7. 模板安装与接口装配

`src/embedder/generated_code_helper.h`

把属性/操作/常量/构造函数安装到接口模板上的统一入口（生成的 `InstallInterfaceTemplate` 使用）。

```cpp
// 配置结构
embd::AttributeConfig{ name, get_callback, set_callback, propertyAttribute, dep, sideEffectType };
embd::OperationConfig{ name, length, callback, propertyAttribute, dep, sideEffectType };
embd::ConstructConfig{ name, length, callback };
embd::ConstantsConfig{ name, value, dep };
embd::ExposedConstructConfig{ name, getter_callback, dep };

// 安装函数
embd::InstallAttributes(isolate, interface_template, signature, attrs);
embd::InstallOperations(isolate, interface_template, signature, ops);
embd::InstallConstants(isolate, interface_template, signature, consts);
embd::InstallExposedConstructs(isolate, interface_template, exposed_constructs);

// 顶层装配（自动设置构造、继承、原型链）
embd::SetupIDLInterfaceTemplate(isolate, wrapper_type_info, instance_pt, prototype_pt,
                                interface_ft, parent_interface_ft);
embd::SetupIDLNamespaceTemplate(isolate, wrapper_type_info, interface_ot);
embd::SetupIDLCallbackInterfaceTemplate(isolate, wrapper_type_info, interface_ft);

// 在普通对象上直接加函数
embd::ObjectAddFunction(obj, "notifyGC", 0, callback);
```

**`Dependence`**（`dep`）：`kConstruct`（构造对象上）、`kPrototype`（原型上，默认）、`kInstance`（每个实例上）。

**`SideEffectType`**：`kHasNoSideEffect`（getter 无副作用，供 V8 优化）/ `kHasSideEffect`（默认，操作）。

---

## 8. Isolate/Context 级数据

### 8.1 `V8PerIsolateData`（`v8_per_isolate_data.h`）

每个 isolate 一份，随 `v8::Isolate` 创建；通过 `embd::V8PerIsolateData::From(isolate)` 获取。

- **模板缓存**：`FindV8Template(key)/AddV8Template(key, tpl)`（`WrapperTypeInfo*` 为 key，`v8::Eternal<v8::Template>` 存储）——保证每种接口的模板只创建一次。`WrapperTypeInfo::GetV8FunctionTemplate` 等依赖该缓存。
- **字典模板缓存**：`FindV8DictionaryTemplate/AddV8DictionaryTemplate`。
- **类型判断**：`HasInstance(wrapper_type_info, value)`。
- **任务调度器**：三级 `v8::TaskRunner`（`kBestEffort/kUserVisible/kUserBlocking`）+ 一个 `uv::TaskRunner`。

### 8.2 `V8PerContextData`（`v8_per_context_data.h`）

每个 context 一份（cppgc 对象），由 `ScriptState` 持有；`Dispose()` 清理。Context 嵌入数据字段索引（`ContextEmbedderDataFields`）：

```
kDebugIdIndex = v8::Context::kDebugIdIndex
kPerContextDataStartIndex
kScriptStateDataStartIndex   // ScriptState 存于此处（GetAlignedPointerFromEmbedderData）
```

`ScriptState::From`/`MaybeFrom`/`ForRelevantRealm` 都从该索引读取 `ScriptState`。

### 8.3 `ThreadState`（`thread_state.h`）

线程级 cppgc 句柄。`GetState().AllocationHandle()` 是 `MakeThreadCppgcObject` 的分配来源。后台线程若需要分配 cppgc 对象，须先 `ThreadState::AttachThread(allocation_handle, heap_handle)`，结束 `DetachThread`。用 `HasThreadState()` 判断当前线程是否已附着。

---

## 9. 异常处理

### 9.1 `ExceptionState`（`exception_state.h`）

Web IDL 异常报告对象，通常由生成代码以引用参数传入接口方法（JSON 中 `"ExceptionState": true`）。

```cpp
void MyMethod(embd::ExceptionState& exception_state) {
  exception_state.ThrowDOMException(embd::DOMExceptionCode::kNotSupportedError,
                                    "Not supported");
  exception_state.ThrowTypeError("Bad argument");
  exception_state.ThrowRangeError("Out of range");
  exception_state.ThrowSecurityError(sanitized, unsanitized);
  if (exception_state.HadException()) { return; }
}
```

- `ThrowDOMException` 实际创建 `DOMException` 对象需要注入工厂：`ExceptionState::SetCreateDOMExceptionFunction(fn)`（由 `core/` 层注册）。
- `RethrowV8Exception(v8::TryCatch&)`：把 V8 挂起异常转交给 ExceptionState。
- `DummyExceptionStateForTesting`：测试用，不抛异常，而是记录 `Code()/Message()`。

### 9.2 `V8ThrowException`（`v8_throw_exception.h`）

快速抛内置 JS 错误（生成代码/工具回调常用）：

```cpp
embd::V8ThrowException::ThrowTypeError(isolate, "Illegal constructor");
embd::V8ThrowException::ThrowRangeError(isolate, "x out of range");
embd::V8ThrowException::CreateError(isolate, msg);   // 只创建不抛
// ThrowError / ThrowReferenceError / ThrowSyntaxError / ThrowWasmCompileError ...
```

### 9.3 `exception_code.h`

`ExceptionCode = int`；`DOMExceptionCode` 枚举覆盖标准 DOMException 错误码（`kNotFoundError=8`、`kNotSupportedError=9`、`kInvalidStateError=11`、`kSyntaxError=12`、`kSecurityError=18`、`kNetworkError=19`、`kAbortError=20`、`kTimeoutError=23`、`kNotAllowedError` 等）。

### 9.4 `exception_messages.h`

`ExceptionMessages` 提供统一格式的报错文案（`FailedToExecute/FailedToGet/FailedToSet/ArgumentNullOrIncorrectType/ConstructorCalledAsFunction/...`），用于生成更友好的错误信息。

---

## 10. 调度与任务

`src/embedder/v8_foreground_task_runner.h`

`V8ForegroundTaskRunner` 实现 `v8::TaskRunner`，把 V8 派发的任务桥接到项目的 `uv::TaskRunner`（run_loop），实现 V8 前台任务与项目事件循环的整合。

```cpp
// 由 V8PerIsolateData 按优先级持有三个实例
std::shared_ptr<v8::TaskRunner> tr =
    embd::V8PerIsolateData::From(isolate)->GetV8TaskRunner(v8::TaskPriority::kUserVisible);

// 投递（V8 内部也通过它跑 GC/后台任务等）
tr->PostTask(std::make_unique<MyV8Task>());
```

支持：`PostTask`、`PostDelayedTask`、`PostIdleTask`、`PostNonNestableTask`、`PostNonNestableDelayedTask`。

---

## 11. 对象构造与暴露

`src/embedder/v8_object_constructor.h`

```cpp
// 用构造函数模板创建实例
v8::MaybeLocal<v8::Object> obj =
    embd::V8ObjectConstructor::NewInstance(isolate, constructor_function, argc, argv);

// 创建接口对象（含原型链/继承）
v8::Local<v8::Function> fn = embd::V8ObjectConstructor::CreateInterfaceObject(
    wrapper_type_info, context, isolate, parent_interface, CreationMode::kInstallConditionalFeatures);

// 构造回调开头调用，验证是 new 调用
embd::V8ObjectConstructor::IsValidConstructorMode(info);
```

`v8_binding.h` 还提供便捷模板：

```cpp
embd::NewFunction<IsolateHandle>(isolate, context);   // 从 WrapperTypeInfo 拿构造函数
embd::NewTemplateInstance(isolate, context, wrappable_ptr);  // 创建实例并关联 wrapper
embd::GetPrototypeTemplate<T>(isolate);
embd::GetInstanceTemplate<T>(isolate);
embd::IsInstance<T>(isolate, value);
```

---

## 12. 持久引用与句柄

### 12.1 `persistent.h`

```cpp
using embd::Persistent<T>       = cppgc::Persistent<T>;      // 强引用（cppgc）
using embd::WeakPersistent<T>   = cppgc::WeakPersistent<T>;  // 弱引用
embd::WrapPersistent(ptr);       // 带源码位置包装
embd::WrapWeakPersistent(ptr);
```

用于在非 GC 对象（如异步任务持有者）中长期保存 cppgc 对象。

### 12.2 `ScopeHandle<T>`（`scope_handle.h`）

`v8::Global<T>` 的 RAII 封装，用于 C++ 成员持有 V8 句柄；支持弱引用与弱回调。

```cpp
embd::ScopeHandle<v8::Context> handle{isolate, context};
handle.Get();          // v8::Local<v8::Context>
handle.SetWeak(parameters, weak_callback);
handle.ClearWeak(); / handle.IsWeak(); / handle.Reset(isolate, value); / handle.Clear();
```

---

## 13. 属性读取辅助

`src/embedder/read_value.h`

从对象/函数上安全读取属性：

```cpp
// 类型化读取，返回 base::Result<v8::Local<T>, bool>
auto r = embd::ReadValue<v8::Object>(isolate, context, target, "prop");
if (r) { v8::Local<v8::Object> o = *r; }

// 标量读取，带默认值
bool b = embd::ReadValue<bool, false>(isolate, context, target, "flag");
uint32_t n = embd::ReadValue<uint32_t, 0>(isolate, context, target, "count");
std::string s = embd::ReadValue<std::string, "">(isolate, context, target, "name");
```

---

## 14. Inspector 调试

`src/embedder/inspector_agent.h`、`inspector_server.h`

- **`InspectorAgent`**：每个调试 Isolate 一个，实现 `v8_inspector::V8InspectorClient` + `V8Inspector::Channel`。
  - `AddContext(context, name)` / `RemoveContext(context)`：把 context 加入调试范围。
  - `DispatchDCPMessage(StringView)`：向调试器派发协议消息。
  - 线程模型：**WebSocket 线程 → isolate 线程**的消息通过 `pending_ops_` 队列（`Enqueue/PumpPendingOps`）+ 条件变量 `WakeUp` 传递，保证暂停/非暂停状态都能可靠处理。
  - 暂停：`runMessageLoopOnPause` / `quitMessageLoopOnPause` / `runIfWaitingForDebugger`。
- **`InspectorServer`**：独立的 WebSocket 服务端（`net::WebSocketServer` + 专用 `uv::RunLoop` + 后台 `std::jthread`），负责 DevTools 前端连接；`OnReceived` 转交 Agent。

使用示例（`src/test/inspector.js`）：

```js
const isolate = new svm.Isolate({ nativeTool: true, inspect: true, port: 12345 });
const session = isolate.session;
session.addContext(isolate.context);
session.dispatchMessage(`{"id":1,"method":"Debugger.enable"}`);
// 打开 devtools://...ws=127.0.0.1:12345 即可断点调试
```

---

## 15. V8 初始化

`src/embedder/v8_initialize.h`

`V8Initialize::InitializeIsolate(isolate)` 统一配置 isolate 级回调：致命错误、堆栈格式化、接近堆上限处理：

```cpp
V8Initialize::FatalErrorCallback(location, message);   // 致命错误
V8Initialize::PrepareStackTraceCallback(context, error, sites);  // Error.prepareStackTrace
V8Initialize::NearHeapLimitCallback(data, current_limit, initial_limit);  // 堆上限
```

---

## 16. 版本兼容宏

`src/embedder/version_macros.h`

```cpp
V8_AT_LEAST(major, minor, build)
V8_AT_MOST(major, minor, build)
V8_IS_EXACTLY(major, minor, build)
V8_IN_RANGE(minMaj, minMin, minBuild, maxMaj, maxMin, maxBuild)
V8_BETWEEN(minMaj, minMin, maxMaj, maxMin)
```

生成代码大量使用 `#if V8_AT_LEAST(13, 0, 0)` 切换 `v8::Object::Unwrap`（tag 解包）与旧式内部字段两种路径。

---

## 17. 常见模式与最佳实践

### 模式 1：新建接口对象并返回

```cpp
// 接口类里提供静态工厂
Node* node = dweb::Node::Create();
// 在回调里
embd::V8SetReturnValue(info, node);   // 自动 ToV8 + 关联 wrapper
```

### 模式 2：异步操作返回 Promise

```cpp
auto* resolver = embd::MakeThreadCppgcObject<embd::ScriptPromiseResolver<Response>>(ss);
v8::Local<v8::Promise> p = resolver->V8Promise();
// 后台线程做网络，完成后：
runner->PostTask(resolver->WrapCallbackInScriptScope(
    [](embd::ScriptPromiseResolver<Response>* r, FetchResult result) {
      r->Resolve(MakeResponse(result));
    }, result));
embd::V8SetReturnValue(info, embd::ScriptPromise<Response>::FromV8Promise(isolate, p));
```

### 模式 3：接收 JS 回调并延迟调用

```cpp
// 参数检查
if (!embd::CheckRequireArgs<embd::ArgItem<MyCallback>>(info)) return;
MyCallback* cb = embd::V8GetArgValue<MyCallback>(info, info[0]);
// 存储（用 cppgc::Member 或 Persistent）
member_ = cb;
// 延迟调用（recv 用 undefined 即可）
v8::Local<v8::Value> recv{v8::Undefined(info.GetIsolate())};
cb->Call(recv, args);
```

### 模式 4：进入 JS realm 操作 V8

```cpp
embd::ScriptState::Scope scope{script_state};
v8::Local<v8::Object> o = ...;
```

### 模式 5：给 window/global 暴露函数

```cpp
embd::ObjectAddFunction(global_object, "myFunc", 1, MyFuncCallback);
// 或通过 JSON operations + kInstance/kPrototype 自动安装
```

### 注意事项

1. **对象分配**：Web 对象一律用 `MakeThreadCppgcObject<T>`；不要在栈上创建 `ScriptWrappable` 子类。
2. **句柄安全**：`v8::Local` 只在 `HandleScope` 内有效；需要长期持有用 `TracedReference`/`ScopeHandle`/`Persistent`。
3. **只在主线程/isolate 线程操作 V8**；后台线程拿到结果后用 `WrapCallbackInScriptScope` 或投递任务回到正确线程。
4. **tag 分配**：`tag/max_subclass_tag` 由生成器按继承关系自动分配（DFS 连续范围）；只改 `parent` 声明、不要手工改 tag 字段，否则与全量自动分配冲突导致 `Unwrap` 类型检查失败。
5. **先跑生成再编译**：改动 JSON 后由 xmake 增量生成；手工新建接口类需确保对应 `v8_*.cpp` 已生成，否则链接报 `wrapper_type_info_` 未定义。
6. **Windows 宏冲突**：类成员名可能与 Windows 对象式宏冲突（`GetMessage/SetPort/GetClassName` 等），生成器已做 `#undef` + 括号包裹处理；手写代码也注意 `#undef`（见 `build-fix.md`）。
7. **异常对象依赖注入**：`ExceptionState::ThrowDOMException` 需先 `SetCreateDOMExceptionFunction`（core 层注册），否则无法创建 `DOMException`。
8. **realm 匹配**：`V8SetReturnValue` 对对象返回值优先用 `ScriptState::ForRelevantRealm`，保证跨 realm 对象在正确 realm 暴露。

---

## 18. 文件索引

| 文件 | 作用 |
|------|------|
| `script_wrappable.h/.cpp` | Web 对象基类、wrapper 关联、对象创建工厂 |
| `script_state.h/.cpp` | 执行环境（Realm）、Scope |
| `script_value.h/.cpp` | `ScriptValue`/`ScriptObject` JS 值封装 |
| `script_promise.h` | `ScriptPromise<T>` 只读封装 |
| `script_promise_resolver_base.h/.cpp` | `ScriptPromiseResolver<T>` 可写解决器 |
| `callback_function_base.h/.cpp` | JS 回调函数封装 |
| `dictionary_base.h/.cpp` | IDL 字典基类 |
| `v8_binding.h` | 字符串转换、模板/构造便捷函数 |
| `v8_interface_bridge.h` | 桥接层基类（解包/类型判断） |
| `v8_get_set_value.h` | `V8GetArgValue` / `V8SetReturnValue` |
| `v8_traits.h` | `ToV8Traits<T>` 统一转 V8 |
| `check_argument.h` | `ArgItem<T>` 类型检查 + `CheckRequireArgs/CheckOptionArg` |
| `exception_state.h/.cpp` | Web IDL 异常状态 |
| `exception_code.h` | `DOMExceptionCode` 枚举 |
| `exception_messages.h/.cpp` | 统一错误文案 |
| `v8_throw_exception.h/.cpp` | 快速抛 JS 内置错误 |
| `generated_code_helper.h/.cpp` | 模板安装（Attribute/Operation/Constants） |
| `v8_object_constructor.h/.cpp` | 对象构造/接口对象创建 |
| `wrapper_type_info.h/.cpp` | 接口类型元数据、解包辅助 |
| `v8_per_isolate_data.h/.cpp` | Isolate 级数据、模板缓存、任务调度器 |
| `v8_per_context_data.h/.cpp` | Context 级数据 |
| `thread_state.h/.cpp` | 线程级 cppgc 句柄 |
| `v8_foreground_task_runner.h/.cpp` | v8::TaskRunner → uv::TaskRunner 桥接 |
| `persistent.h` | cppgc Persistent/WeakPersistent 别名 |
| `scope_handle.h` | v8::Global RAII 封装 |
| `read_value.h` | 属性读取辅助 |
| `inspector_agent.h/.cpp` | V8 Inspector 客户端/Channel |
| `inspector_server.h/.cpp` | DevTools WebSocket 服务 |
| `v8_initialize.h/.cpp` | Isolate 初始化（致命错误/堆栈/堆上限） |
| `version_macros.h` | V8 版本比较宏 |
| `emb_string.h/.cpp` | `embd::String`/`String16` |
| `js_type.h` | IDL 类型标签（`JSAny/JSString/...`） |
| `vendor/` | 内置 v8-inspector 头（12.0.0 / 13.0.0） |

---

## 19. 构建说明

```lua
-- src/embedder/xmake.lua
target("embedder")
    set_kind("static")
    add_deps("base", "run_loop")
    -- ADDON 模式（配置了 node_dir）：
    --   include node 头文件、链接 node、定义 ADDON 宏（kCppGCEmbedderID = 0x90de）
    -- 独立模式（v8_dir）：
    --   引入 V8 头文件/链接 v8_monolith、定义 cppgc/Oilpan 相关宏
```

依赖关系：`base`（日志、智能指针、hash_map）→ `run_loop`（任务调度）→ `embedder` → `webcore`/`addon`。
