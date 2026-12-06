# dao/base —— 基础库使用文档

`dao/base` 是 DaoWeb 的**基础工具库**，**不依赖 V8 / Node**，被 `v8_embedded`、`run_loop`、`cro_network`、`network`、`webcore`、`addon` 等所有模块共同依赖。提供：断言、智能指针/引用计数、回调、Result、哈希表、RAII 工具、等待同步原语等（日志由 `src/chromium-base` 的 `base/logging.h` 与 spdlog 提供）。

> 命名空间：所有组件位于 `dao::base::`。
> 目标类型（`src/dao/base/xmake.lua`）：头文件静态库 `base`、C++20 模块库 `base.module`
> 与模块冒烟 `base.module.test`；`src/dao/xmake.lua` 另有二层模块目标 `dao.base`
> （`export import base;`）。下游统一 `add_deps("dao::base")`。

---

## 1. 依赖

`src/dao/base/xmake.lua` 声明的第三方依赖：

| 包 | 用途 | 备注 |
|----|------|------|
| `abseil` | 容器、`any_invocable` / `function_ref` | 固定版本 `20260107.0`（与 dweb/gRPC 的 abseil 对齐，见 AGENTS §6.18） |
| `spdlog` | 日志后端 | `header_only = true`；Debug 下 `SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE` |
| `mimalloc` | 高性能内存分配器 | `configs = { override = true }`，定义 `ENABLE_MINIMALLOC`（`--enable_minimalloc` 选项目前只是预留、尚未接线） |

> `src/dweb/main.cpp` 在 `#ifdef ENABLE_MINIMALLOC` 下额外调用 `mi_option_set(...)` 调整 arena/numa 参数。

---

## 2. 宏与配置

### 2.1 `config.h`

```cpp
BASE_EXPORT        // 导出/导入标记（Windows DLL 场景；静态库下为空）
DEBUG              // 兼容 _DEBUG / DEBUG_ 自动定义
_DCODE_            // DEBUG 下为 1，否则 0

// 仅 Debug 生效的代码块
DCODE( statement; )

// Debug 走 x，Release 走 y
CODE( x, y )
```

### 2.2 `check.h` —— 断言

```cpp
BT_CHECK(cond)        // 始终检查，失败即终止（absl）
BT_CHECK_EQ(a, b) / BT_CHECK_NE(a, b)
BT_DCHECK(cond)       // 仅 Debug 检查；Release 展开为空
BT_DCHECK_EQ(a, b) / BT_DCHECK_NE(a, b)
```

> 代码中的 `BT_CHECK` / `BT_DCHECK`（如 `v8_embedded`、`run_loop`）均来自这里。

---

## 3. 组件详解

### 3.1 `callback.h` —— 回调类型

基于 absl 的现代回调：

```cpp
using dao::base::Callback<T>   = absl::AnyInvocable<T>;   // 可移动、类型擦除的可调用对象
using dao::base::CallbackRef<T> = absl::FunctionRef<T>;   // 非拥有的函数引用（轻量、可拷贝）
```

```cpp
dao::base::Callback<void()> cb = [] { ... };
cb();

void TakeFn(dao::base::CallbackRef<void(int)> ref) { ref(42); }
```

`run_loop`、`cro_network`、`v8_embedded` 的回调（如 `net::ResponseCallback`、`dao::base::Callback<void()>`）都基于此。

### 3.2 `result.h` —— Result 类型

类似 `std::optional` 的返回值/错误封装，支持链式 `Then`：

```cpp
using dao::base::result_value;   // 构造成功值：Result{dao::base::result_value, value}
using dao::base::result_error;   // 构造错误：   Result{dao::base::result_error}

dao::base::Result<T, void> r;            // 空 = 错误
dao::base::Result<T, void> r{value};     // 成功
r.HasValue(); / bool(r);
r.Value();                          // 取成功值（BT_CHECK 非空）

// 链式
r.Then([](T& v) { ... });                       // 仅成功分支
r.Then([](T& v) { ... }, [] { ... });           // 成功/错误分支，可返回新 Result
```

> `read_value.h` 中 `embd::ReadValue<T>` 返回 `dao::base::Result<v8::Local<T>, bool>`，用法见 `src/v8_embedded/README.md`。

### 3.3 `ref_counter.h` —— 引用计数智能指针

**计数器基类**（需被 T 继承）：

```cpp
class MyObject : public dao::base::ThreadSafeRefCounter<MyObject> { ... };   // 原子计数，跨线程安全
class MyObject : public dao::base::ThreadUnsafeRefCounter<MyObject> { ... }; // 非原子，单线程
```

**智能指针**（类似 `boost::intrusive_ptr`）：

```cpp
dao::base::RefCounter<T> ptr{new T{...}};   // 自动 add_ref
ptr.Get() / ptr-> / *ptr / bool(ptr);
ptr.Reset(new T); / ptr.Detach(); / ptr.Swap(other);
// 支持多态：RefCounter<Base> 可从 RefCounter<Derived> 拷贝/移动构造
```

`concept IsRefCounted` 判断类型是否为线程安全计数。项目里大量使用（`Scheduler`、`uv::RunLoop`、`uv::TaskRunner`、`InspectorAgent/Server` 等）。

### 3.4 `hash_map.h` —— 哈希表别名

```cpp
template <typename K, typename V>
using dao::base::NodeHashMap = absl::node_hash_map<K, V>;   // 指针/迭代器稳定

template <typename K, typename V>
using dao::base::FlatHashMap = absl::flat_hash_map<K, V>;   // 更快、内存更紧凑
```

### 3.5 日志

`dao/base` **不再自带 logger**：日志统一用 spdlog（`addon`/`dweb` 的 `Initialize()` 配置文件+控制台双 sink），
或 `src/chromium-base` 的 `base/logging.h`（Chromium 风格 `LOG(INFO)`）。

### 3.6 `pimpl_wrapper.h` —— Pimpl 包装

```cpp
class Foo {
 public:
  Foo() : impl_{args...} {}
  // 禁止堆分配、禁止拷贝；支持移动
 private:
  dao::base::PimplWrapper<Impl> impl_;
};
```

成员访问用 `impl_->`；比较 `impl_ == ptr`、`bool(impl_)`。

### 3.7 `raw_ptr.h` —— 裸指针的 RAII 包装

仅表达"非拥有"，析构置空、解引用带断言：

```cpp
dao::base::RawPtr<T> p{ptr};
p.Get() / p.get();          // 取裸指针
p.GetSafePtr();             // 断言非空后返回
p.Reset(ptr); / p.Release();// 重置 / 释放（转交所有权）
*p / p->;  bool(p);
```

`SchedulerImpl`、`SchedulerNodeImpl`、`CustomData` 等成员大量使用。

### 3.8 `scope_guard.h` —— 作用域守卫

进入时执行 `enter`，析构（或 `Release()` 后不）执行 `exit`：

```cpp
dao::base::ScopeGuard guard{[] { /* enter */ }, [] { /* exit */ }};
guard.Release();   // 取消 exit
```

### 3.9 `waiter.h` —— 线程等待同步

**`LazyWaiter<T>`**：用 `std::atomic<bool>` + `wait/notify`（无锁忙等）：

```cpp
dao::base::LazyWaiter<T> w;
w.Wait();                       // 阻塞直到 Notify
dao::base::Result<T, void> r = w.WaitFor();   // 等待并取走值
w.SetValue(v);                  // 设置并唤醒
w.IsFinished(); / w.Reset();    // 查询 / 重置
```

**`SpinWaiter<T>`**：自旋等待（`while(!test())`），用于极短临界区；`LazyWaiter<void>` 为无值变体。

> `run_loop` 的 `SyncTask` 用 `LazyWaiter` 实现跨线程同步结果；`Scheduler::GetWaiter()` 返回 `SpinWaiter<void>`。

---

## 4. 构建说明

```lua
-- src/dao/base/xmake.lua
target("base")                  -- 头文件静态库（header-only）
    set_kind("static")
    add_headerfiles("**.h")
    add_includedirs(".", "..", "../..", { public = true })
    add_defines("NOMINMAX", { public = true })
    if is_mode("debug") then
        add_defines("SPDLOG_ACTIVE_LEVEL=SPDLOG_LEVEL_TRACE", { public = true })
    end
    add_packages("abseil", "spdlog", { public = true })
    add_defines("ENABLE_MINIMALLOC", { public = true })
    add_packages("mimalloc", { public = true })

target("base.module")           -- C++20 模块库（module base）
    set_kind("static")
    add_headerfiles("**.h")
    add_files("**.ixx", "**.cppm", { public = true })
    add_packages("abseil", { public = true })

target("base.module.test")      -- 模块消费冒烟（test/module.cppm，import base;）
    set_kind("binary")
    add_files("test/module.cppm")
    add_deps("base.module")

-- src/dao/xmake.lua（namespace dao）
target("dao.base")              -- 二层模块 dao.base：export import base;
    set_kind("static")
    add_files("dao.base.cppm")
    add_deps("base.module")
```

- `base` **header-only**（没有 `.cpp` 编译单元），`add_includedirs` 为 public，下游模块直接 `#include "dao/base/xxx.h"`。
- 依赖会传递：下游（如 `v8_embedded`、`run_loop`）不需要重复声明这些包。
- `base.module` 是 C++20 模块库（`base.cppm` + `*.ixx`），`base.module.test` 用
  `test/module.cppm` 做消费冒烟（`import base;`）；`dao.base` 是 `src/dao` 下
  `dao.base.cppm` 的模块目标（`export import base;`）。

---

## 4.1 C++ 模块（`base` / `dao.base`）

`src/dao/base/base.cppm` 把基础库中**非宏**的组件导出为模块 `base`：

* 导出：`Callback` / `CallbackRef` / `CallbackType`、`Result` + `result_value`/`result_error`、
  `RefCounter` + `ThreadSafeRefCounter`/`ThreadUnsafeRefCounter`/`IsRefCounted`、
  `NodeHashMap`/`FlatHashMap`/`NodeHashSet`/`FlatHashSet`、`PimplWrapper`、`RawPtr`、
  `ScopeGuard`、`LazyWaiter`/`SpinWaiter`。
* 不导出：`config.h`（`BASE_EXPORT`/`DCODE`/`CODE`）与 `check.h`（`BT_CHECK*`）是宏头，
  C++ 模块无法导出宏，继续按头文件使用。

`src/dao/dao.base.cppm` 是二层模块 `dao.base`：`export module dao.base; export import base;`，
`import dao.base;` 即可获得 `base` 的全部导出。

构建/使用：

```lua
xmake build -y dao::base.module          # C++20 模块库（module base）
xmake build -y dao::dao.base             # 二层模块 dao.base（export import base;）
xmake build -y dao::base.module.test     # 最小消费方（见下方说明）
```

```cpp
import dao.base;   // 或 import base;

dao::base::RefCounter<MyObject> ptr{new MyObject{}};
dao::base::Result<int, void> result{42};
dao::base::FlatHashMap<int, int> map;
dao::base::Callback<int(int)> cb = [](int v) { return v * 2; };
```

> `base.module.test` 目标当前链接失败（`test/module.cppm` 作为模块单元没有入口对象，
> LNK4001/LNK1561）；验证模块库本身用 `xmake build -y dao::base.module` 即可。
>
> 现状：`base`（头文件目标）仍以 `#include "dao/base/..."` 形式被主工程使用，模块目标独立构建。
> 原因：xmake 的 `build.c++.modules` 扫描会在构建前递归扫描所有目标的 include；
> 主工程大量目标依赖 webidl 生成头（扫描阶段可能尚未生成），且约 600 处
> `#include "dao/base/..."` 与 10 个公开 `.h` 需要一起改造。模块目标本身已可干净构建，
> 全工程切换需要先解决生成头与模块扫描的顺序问题。

## 5. 文件索引

| 文件 | 作用 |
|------|------|
| `base.cppm` | C++20 模块 `base`（导出非宏组件） |
| `xmake.lua` | 目标 `base` / `base.module` / `base.module.test` |
| `test/module.cppm` | 模块消费冒烟（`import base;`，目标 `base.module.test`） |
| `../dao.base.cppm` | 二层模块 `dao.base`（`export import base;`） |
| `config.h` | `BASE_EXPORT`、`DEBUG`、`DCODE/CODE` 宏 |
| `check.h` | `BT_CHECK` / `BT_DCHECK` 断言 |
| `callback.h` | `dao::base::Callback` / `CallbackRef` |
| `result.h` | `dao::base::Result<T, E>` 与链式 `Then` |
| `ref_counter.h` | 引用计数基类 + `RefCounter<T>` 智能指针 |
| `hash_map.h` | `NodeHashMap` / `FlatHashMap` |
| `pimpl_wrapper.h` | `PimplWrapper<T>` |
| `raw_ptr.h` | `RawPtr<T>` 非拥有裸指针包装 |
| `scope_guard.h` | `ScopeGuard` 作用域守卫 |
| `waiter.h` | `LazyWaiter<T>` / `SpinWaiter<T>` 等待同步 |
