# bench/leak —— QtV8 内存泄漏测试

回答的问题：**项目是否存在内存泄漏？在哪些路径上？已修复并回归。**

## 结论（修复后）

| # | 问题 | 修复 | 修复前证据 | 修复后验证 |
|---|------|------|-----------|-----------|
| 1 | `SequenceManager::timer_registry_` 一次性定时器条目从不删除 | `RunTasks()` 执行一次性任务时按 `timer_id` 删除；`Shutdown()` 清表 | 10 万个延时任务后仍多 120,006 块 / 10.33 MiB，随调用次数线性增长 | 5 轮 × 2 万任务，第 2 轮起每轮 **+0 块 / +0 字节**（`timer-registry-fixed.log`） |
| 2 | `clearTimeout` 只置取消标记，任务与 `cppgc::Persistent<TimerCallback>` 留在堆里直到原截止时间 | `CancelTimer()` 立即从延迟堆删除任务（`TaskQueue::RemoveDelayedTask`），回调/persistent 立刻释放 | 5000 个 1 小时定时器 `clearTimeout` 后每轮 cppgc +273 KiB、V8 +137 KiB、私有内存 +1.8 MiB | 3 轮 × 5000：每轮 **+0 KiB**，私有内存 8.27→8.28→8.27 MiB（`clear-timers-js-fixed.log`） |
| 3 | GUI 日志 `QPlainTextEdit` 只追加、从不裁剪 | `logOutput->setMaximumBlockCount(5000)`，超出自动丢最旧 block（并关闭 undo） | 20 万行 → +168 MiB，`blockCount` 永不下降 | 同样 20 万行，`blockCount` 稳定 5000，私有内存收敛在 ~14.6 MiB（`gui-log-fixed.log`） |
| 4 | `RunLoop` 用 `new` 分配 `uv_loop_t`/`uv_async_t`，析构不 `delete` | 析构在 `uv_loop_close` 后 `delete uv_async_` / `delete uv_loop_`（外部 loop 不拥有） | 每次创建 RunLoop 泄漏一对 | 从 RunLoop 创建前基线统计，销毁后 **blocks=0 bytes=0** |
| 5 | `InspectorAgent::lifetime_token_` 故意不释放 | 保留现状（代码注释已说明 V8 无法取消 RequestInterrupt） | 每调试会话 16 B | 未修复，属于有意为之 |

另外修复了测试中发现的 HTTP/2 `SetReuseConnections(false)` 并发崩溃（见 §8.1）。

网络层和 V8 对象生命周期**没有发现按请求/按脚本增长的泄漏**（详见 §7）。

## 修复摘要

| 文件 | 改动 |
|------|------|
| `src/run_loop/sequence_manager.cpp` | 一次性定时器触发/丢弃时删除 `timer_registry_` 条目；`CancelTimer` 立即从延迟堆移除任务；`Shutdown` 清空注册表并断开 uv_async |
| `src/run_loop/task_queue.{h,cpp}` | 新增 `RemoveDelayedTask(timer_id)`（延迟堆内按 id 删除并重建堆） |
| `src/run_loop/run_loop.{h,cpp}` | 记录是否拥有 `uv_loop_t`；析构 `delete uv_async_` / `uv_loop_` |
| `src/gui/QtV8GUI.cpp` | 日志控件最大 5000 block；析构里显式 `v8_thread_.reset()`（join 后再销毁 `log_buffer_`） |
| `src/gui/run_manager.cpp` | 调试关闭对空 agent 容错；`End()` 复位 `debug_` |
| `src/network/network_service.cpp` | H2Entry 增加 `pool_owned`；reuse 关闭时不登记共享池；独占连接延后退役/关闭，修复会话内析构打开的 transport；退役列表按 close 回调及时回收 |
| `xmake.lua` / `bench/leak/**` | 新增默认关闭的 `--leak_tests=y` 选项和测试工程（不影响正常构建） |

---

## 1. 测试方法

三层证据，互相印证：

1. **C++ 堆分配追踪**（`src/alloc_tracker.cpp`）
   - 替换进程内全局 `operator new/delete`，每个块前放 header，用侵入式链表记录存活块；
   - 每个块记录单调递增序号，可在预热后设基线，只统计“基线之后仍存活”的分配；
   - 可选抓取调用栈（`RtlCaptureStackBackTrace` + DbgHelp 符号化）定位来源。
   - 只覆盖 C++ `operator new`（项目自身代码、STL）；BoringSSL/nghttp2/lsquic 等第三方 C 库的 `malloc` 不在内，因此同时看进程内存。
2. **分阶段重复负载**：相同工作量重复 N 个阶段。无泄漏时 1–2 个阶段后 live blocks/bytes 和私有内存应收敛；真泄漏表现为每阶段近似线性增加。
3. **V8/cppgc 堆统计**：`Isolate::GetHeapStatistics()` + `CppHeap::CollectStatistics()`，在强制 GC（`LowMemoryNotification()`，脚本里额外 `gc()`）后采样。

进程内存取自 `GetProcessMemoryInfo` 的 `PrivateUsage` / `WorkingSetSize`。

> V8 的 `v8_monolith.lib` 自带 allocator shim，定义了自己的 `operator new/delete`；因此 V8 目标 `leak_v8` **不能**链接分配追踪器（LNK2005），只使用 V8/cppgc 统计 + 进程内存。C++ 堆证据来自 `leak_net` / `leak_runloop`。

## 2. 构建与运行

网络层（独立工程，不参与主工程构建）：

```powershell
cd bench/leak
xmake f -P . -y -m release
xmake build -P . -y leak_net leak_runloop
```

V8/GUI 层（需要主工程的 WebIDL 生成规则，通过 `--leak_tests=y` 打开）：

```powershell
xmake f -y --leak_tests=y -m debug    # 或 -m release
xmake build -y leak_v8 leak_gui_log
```

运行示例：

```powershell
# 本地 HTTP/1.1 服务端
bench\network\build\windows\x64\release\bench_server.exe --port=18080 --body=64

# 50 万请求 keep-alive
bench\leak\build\windows\x64\release\leak_net.exe `
  --url=http://127.0.0.1:18080/ --mode=keepalive `
  --phases=5 --requests=100000 --inflight=64 --warmup=1000

# 定时器注册表泄漏（C++ 层）
bench\leak\build\windows\x64\release\leak_runloop.exe --phases=5 --tasks=20000

# JS setTimeout 泄漏（真实绑定）
build\windows\x64\debug\leak_v8.exe --mode=timers --rounds=4 --count=20000 --pump-ms=1500

# clearTimeout 保留
build\windows\x64\debug\leak_v8.exe --mode=clear-timers --rounds=3 --count=5000

# GUI 日志增长
build\windows\x64\debug\leak_gui_log.exe
```

`leak_net` 模式：`keepalive`、`noreuse`、`abort`（发送后取消）、`timeout`（配合 `tools/hang_server.js`）、`refused`、`mixed`。
`leak_v8` 模式：`objects`、`timers`、`clear-timers`、`compile`、`sync-xhr`、`isolate-cycles`。

## 3. 泄漏 1：一次性定时器注册表（`timer_registry_`）

调用链：

```
setTimeout(fn, ms)                       src/core_sdk/dao.cpp:56-66
  -> TaskRunner::PostTimeoutTask          src/run_loop/task_runner.h:69-78
  -> SequenceManager::PostDelayedTask     src/run_loop/sequence_manager.cpp:40-72
       timer_registry_[timer_id] = ...    sequence_manager.cpp:66-69   <-- 插入
```

`timer_registry_` 只在 `CancelTimer()`（`sequence_manager.cpp:74-81`）里 `erase`。
一次性延时任务正常触发时，`RunTasks()`（`sequence_manager.cpp:83-134`，任务执行处 115-121）
只是调用并销毁 `PendingTask`，**从不删除注册表条目**；`Shutdown()`（136-142）也只清队列、不清注册表。

实测（`results/timer-registry-cpp.log`，Release）：

```
[phase 1/5] fired=20000   live blocks=40006  bytes=7384621
[phase 2/5] fired=20000   live blocks=60006  bytes=9208109
[phase 3/5] fired=20000   live blocks=80006  bytes=12375085
[phase 4/5] fired=20000   live blocks=100006 bytes=12855085
[phase 5/5] fired=20000   live blocks=120006 bytes=13335085
=== 释放最后一个 TaskRunner 后 ===
[after-task-runner-reset] live blocks=0  bytes=0
```

即：**每投递一个一次性延时任务，就永久多一个注册表条目**，直到 `SequenceManager` 析构
（产品里是 `RunManager::End()`，即程序退出）。JS 侧同样可测（`results/timers-js.log`）：
4 轮 × 2 万 `setTimeout`，私有内存 16.86 → 18.80 → 21.97 → 22.59 MiB，`gc()` 不下降；
isolate 销毁后降到 5.73 MiB。

量级：约 50–200 B/次（absl 哈希表槽 + `shared_ptr<atomic_bool>` 控制块 + 分配器开销）。
一个长时间运行、脚本里频繁用 `setTimeout`/轮询的工具，内存会持续缓慢上涨。

V8 内部的延时前台任务（`src/v8_embedded/v8_foreground_task_runner.cpp:38-44,60-66`）
走同一条路径，也会留下条目。

**修复（已实现）**：`RunTasks()` 执行一次性任务前按 `timer_id` 从 `timer_registry_`
删除；被取消丢弃的任务也补擦一次；`SequenceManager::Shutdown()` 清空注册表。
回归（`results/timer-registry-fixed.log`）：5 轮 × 2 万任务，第 2 轮起
`live_since_baseline` 每轮 **+0 块 / +0 字节**，5 轮后仍为 20,007 块平台。

## 4. 泄漏 2（已修复）：`clearTimeout` 后 handler 仍被保留到原截止时间

`Dao::SetTimeout` 把 `cppgc::Persistent<TimerCallback>` 捕获进投递的 lambda
（`src/core_sdk/dao.cpp:63-65`）；这个 lambda 存在 `TaskQueue` 的 delayed heap 里
（`src/run_loop/task_queue.cpp:35-40`）。

`CancelTimer()` 只做 `cancel_token->store(true)` + 删注册表（`sequence_manager.cpp:74-81`），
**不会把任务从 delayed heap 移除**。被取消的任务只有在原定时间到达、被移到 work queue 时
才因 token 被丢弃（`task_queue.cpp:52-73`）。因此：

```js
const id = setTimeout(() => { /* 捕获大闭包 */ }, 3600000);
clearTimeout(id);
```

这 1 小时内，`TimerCallback`（及其到 JS 函数、`args_` 的 `TracedReference`）一直是强根，
`gc()` 无法回收。

实测（`results/clear-timers-js.log`，3 轮 × 5000 个 1 小时定时器 + 立即 `clearTimeout`）：

```
cppgc used: 273 -> 547 -> 820 KiB   (+273 KiB/轮)
v8 used:    240 -> 377 -> 514 KiB   (+137 KiB/轮)
private:    9.60 -> 11.14 -> 13.09 MiB (+~1.8 MiB/轮)
```

每轮结束后都执行了 `gc()` + `LowMemoryNotification()`，数值不下降；isolate 销毁后才释放。

单次约 56 B cppgc + 28 B V8 堆 + 宿主分配；如果闭包捕获大对象（ArrayBuffer、DOM 树等），
保留量可以是 MB 级。相比“永久泄漏”，这是“有上限但上限是原 timeout 时长”的保留，
长延时（30 s、5 min、1 h）场景影响明显。

**修复（已实现）**：`CancelTimer()` 在置取消标记、删注册表之后，调用新增的
`TaskQueue::RemoveDelayedTask(timer_id)` 立即把任务从 delayed heap 删除（锁内扫描 +
重建堆），任务捕获的 callback / `cppgc::Persistent` 当场释放，不再等原截止时间。
回归（`results/clear-timers-js-fixed.log`）：3 轮 × 5000 个 1 小时定时器，
cppgc used 每轮 **+0 KiB**，私有内存 8.27→8.28→8.27 MiB。

## 5. 泄漏 3（已修复）：GUI 日志控件无界增长

`QtV8GUI::FlushLogs()`（`src/gui/QtV8GUI.cpp:160-170`）每 33 ms（`QtV8GUI.cpp:103`）
把缓冲区里的日志 `appendPlainText` 到 `ui_->logOutput`，但**从不删除旧 block**。
`CleanLogs()`（142-145）只在用户点“清空”时清一次。

`QPlainTextEdit` 默认 `maximumBlockCount == 0`，Qt 不会自动裁剪；undo 栈默认开启，
每次 append 还会留 undo 命令。实测（`results/gui-log.log`，Debug 构建）：

```
[  20000] private=26.10 MiB  blocks=20000
[ 100000] private=89.76 MiB  blocks=100000
[ 200000] private=173.44 MiB blocks=200000
average retained per line: 881.3 bytes
```

200k 行 ≈ +168 MiB，页面关掉前不会回落。Release 构建的每行成本更低（约 200–350 B/行），
但增长趋势相同。脚本里 `console.log` 循环越多、运行时间越长，增长越快。

**修复（已实现）**：构造函数里 `ui_->logOutput->setMaximumBlockCount(5000);`，
超出后 Qt 自动丢弃最旧 block，同时关闭 undo/redo。
回归（`results/gui-log-fixed.log`）：同样追加 20 万行，`blockCount` 稳定在 5000，
私有内存从 10 MiB 收敛到 ~14.6 MiB 后不再增长（修复前 +168 MiB）。

## 6. 泄漏 4（已修复）：`RunLoop` 的 uv 结构体

`src/run_loop/run_loop.cpp:12-13`（以及 :29 的第二个构造函数）用 `new` 分配
`uv_loop_t` 和 `uv_async_t`；析构函数（49-77）只 `uv_close` + `uv_loop_close`，
**没有 `delete`**。`uv_close` 只注销句柄，不释放调用方分配的内存。

每次 `new uv::RunLoop` 泄漏一对（约 0.5–1.3 KB）。产品中：

- GUI 主循环：1 次/进程（`run_manager.cpp:30`）；
- 每个调试会话：`InspectorServer` 再建一个（`inspector_server.cpp:28`），即每次开关调试 +1 对。

**修复（已实现）**：`RunLoop` 记录 `owns_uv_loop_`，析构在 `uv_loop_close` 成功后
`delete uv_async_` 和 `delete uv_loop_`（外部传入的 loop 不删除）。
回归：以创建 RunLoop 之前的分配序号为基线，销毁后 `blocks=0 bytes=0`。

## 7. 未发现泄漏的路径（重点）

| 场景 | 负载 | 结果 |
|------|------|------|
| HTTP/1.1 keep-alive | 3×100k（`network-h1-keepalive.log`） | 私有内存 8.3–9.8 MiB 波动；live blocks 258→259→259，bytes 36 KiB 平台；64 条连接复用 300,936 次 |
| HTTP/2 keep-alive | 3×20k，单条 h2 连接（`network-h2-keepalive.log`） | 私有内存 3.7–5.0 MiB（一次 5.03 采样后回落）；live blocks 18→17→19；60,500 请求 `h2_created=1` |
| HTTP/3（QUIC） | 3×3000（aioquic 本地服务端） | 4.3–4.5 MiB 平稳；live blocks 16→17→17 |
| HTTPS / TLS 会话 | 3×10k keep-alive；4×1000 每请求新建连接（4100 次握手） | 均平稳；live blocks 51 / 17 |
| 请求取消 `abort` | 3×1000，连接建立中取消（`--reuse=0`） | 平稳；取消路径无残留 |
| 超时 `timeout` | 4×1000，150 ms 超时打挂起服务端 | 首轮初始化 74 个块后平稳（82 个块）；Stop 后释放 |
| 连接拒绝 `refused` | 4×2000 | 平稳；19 个块为静态缓存 |
| 4 网络线程分片 | 3×50k | 平稳 |
| V8 `new Request()` 对象 churn | 3×20k（`objects-js.log`） | 每轮 GC 后 cppgc used=0；私有内存 8.2–8.8 MiB 平稳 |
| 反复编译脚本 | 4×500 个函数 | V8 used 103 KiB 恒定 |
| 同步 XHR | 4×200（`sync-xhr`） | 平稳，cppgc 0 |
| isolate 创建/销毁 | 5 轮 × 5000 对象 | 每轮私有内存 5.36 MiB，完全平稳 |

结论：**网络层的请求/连接/TLS/HTTP2/HTTP3/取消/超时/错误路径没有可测到的按请求泄漏；
V8 的 wrapper 对象、脚本编译、同步 XHR、isolate 生命周期也没有。**

## 8. 附带发现（已修复）

### 8.1 HTTP/2 + 关闭连接复用 + 并发请求 → 访问违例

复现（修复前）：

```powershell
node bench/leak/tools/h2_server.js      # 本地 h2 服务端（输出 PORT）
bench\leak\build\windows\x64\release\leak_net.exe `
  --url=https://127.0.0.1:<PORT>/ --mode=noreuse --http-version=2 `
  --phases=1 --requests=2 --inflight=2
# exit=-1073741819 (0xC0000005)
```

inflight=1 正常；inflight≥2 必现。cdb 栈：

```
leak_net!uv_walk+0x88
leak_net!net::NetworkThread::Impl::Run+0x1b1     (network_thread.cpp:167-174 uv_walk)
```

访问地址是 `0xFEEEFEEE`（已释放堆内存），说明 loop 的 handle 链表里有一个已被释放的
`uv_handle_t`。

根因：`StartHttp2()` 在 `reuse_connections == false` 时也会 `h2_pool[key] = entry`
（旧 `network_service.cpp:1383`）。并发的同源请求各自新建 `H2Entry` 并覆盖同一个 key；
先完成的请求在 `RemoveContext()` 里 `context->h2_entry.reset()`，如果它是最后一个引用，
`H2Entry` 连同**仍然打开的 `TlsClient`** 一起析构。`TlsClient::~TlsClient()`
（`tls_client.cpp:750-766`）在未 close 的情况下 `uv_close(&tcp, nullptr)` 后立刻释放对象，
而 libuv 要求 handle 内存存活到 close 回调执行，后续 `uv_walk` 就访问到已释放的 handle。

修复（已实现）：

- `H2Entry` 增加 `pool_owned`；`reuse_connections == false` 时独占连接**不登记**到共享
  `h2_pool`；
- `CloseTransport()` 对非池持有的 entry 投递任务到下一轮循环再 `RetireH2Entry()`：
  不能从 nghttp2 的 `OnStreamClose` 回调里同步 `nghttp2_session_del` 正在执行的 session；
- `RetireH2Entry()` 保留 close 回调，不再 `Detach()`；关闭完成后 `OnH2EntryClosed()`
  把 entry 从 `retired_h2_entries` 移除；退役清理移出 `reuse_connections` 分支；
- `ShutdownAll()` 对未完成请求的独占 h2 entry 先退役，避免 Stop 时析构打开的 transport。

回归（`results/h2-reuse-off-fixed.log`）：3 轮 × 1000 请求、inflight=8、每请求新建
h2 连接（`h2_created=3050`），无崩溃；live blocks 1→1→1，私有内存 4.6 MiB 平稳，
Stop 后归零；HTTP/2 keep-alive 60,500 请求仍只建 1 条连接、无增长
（`network-h2-keepalive-fixed.log`）。

### 8.2 GUI 退出顺序：`log_buffer_` 先于 V8 线程销毁

`QtV8GUI` 的成员顺序是 `ui_, v8_thread_, timer_log_flush_, log_buffer_, js_highlighter_`
（`src/gui/QtV8GUI.h:68-72`），析构顺序相反：`log_buffer_` 在 `v8_thread_` **之前**销毁。
旧 `~QtV8GUI`（`QtV8GUI.cpp:109-120`）只调用 `v8_thread_->Quit()` 投递停止任务，并不 join；
真正 join 发生在稍后 `~QtV8Thread()`（`qt_v8_thread.cpp:13-16`）。

如果关闭窗口时 isolate 线程还在执行一个长时间 JS 任务，该任务里的 `console.log`
会经 `QtConsoleDelegate::Log -> QtV8GUI::AddLog -> LogBuffer::push`
（`qt_console_delegate.cpp:42`、`QtV8GUI.cpp:126-128`）访问已析构的 `QMutex/QStringList`；
`RunManager::GetUI()` 返回的 `base::RawPtr` 不会在 GUI 析构时置空，起不到保护作用。

修复（已实现）：`~QtV8GUI` 在停止日志定时器后显式 `v8_thread_.reset()`，等 V8 线程
真正退出（`~QtV8Thread` 里 `TerminateExecution()` + `wait()`）再让 `log_buffer_` 等成员
析构。同时 `RunManager::DisableDebug()` 对尚未创建的 `inspector_agent_` 做空指针检查，
`End()` 复位 `debug_`。回归：Debug 版 QtV8.exe 启动后 `CloseMainWindow()` 正常退出，
`exit=0`。

## 9. 测试局限

- 分配追踪只覆盖 `operator new/delete`，不覆盖第三方 C 库的 `malloc`；判断网络层时同时看
  进程私有内存，结论一致。
- 进程内存包含分配器保留（arena/freelist），因此不只看绝对值，主要看“相同负载重复后是否
  继续增长”以及 live block 数。
- 定时器泄漏测试使用 1 小时延时放大 `clearTimeout` 的保留窗口；真实代码的保留时间等于原
  timeout，长延时场景同样成立。
- GUI 日志测试是 Debug 构建（每行成本偏高）；修复前用未裁剪模式验证增长，修复后用
  `--max-blocks=5000` 验证收敛，Release 下每行成本更低但行为一致。
