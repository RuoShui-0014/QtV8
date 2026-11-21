# bench/network —— 网络层基准与横向对比

独立 xmake 工程（不参与主工程构建），用于测量 `src/network` 的 `NetworkService`
吞吐/延迟，并与常见 C/C++ 网络库在同一台机器、同一个服务端上对比。

## 目录

| 文件 | 说明 |
|------|------|
| `src/bench_server.cpp` | libuv 单线程 HTTP/1.1 服务器：keep-alive、固定响应体、无日志 |
| `src/bench_net.cpp` | 本模块客户端：同步 `Execute`（多线程）/ 异步在途（单线程） |
| `src/bench_curl.cpp` | libcurl `easy` 接口，每线程一个 handle、连接复用 |
| `src/bench_httplib.cpp` | cpp-httplib `Client`，keep-alive |
| `src/bench_common.h` | 参数解析、URL 解析、延迟分位数统计 |

## 构建

```powershell
cd bench/network
xmake f -P . -y -m release
xmake build -P . -y bench_server bench_net bench_curl bench_httplib
```

> 该目录位于主工程内部，xmake 默认会向上找到主工程，因此必须加 `-P .`。

## 运行

```powershell
# 终端 1：本地服务端，--body 指定响应体大小
build\windows\x64\release\bench_server.exe --port=8080 --body=2

# 终端 2：各客户端（--requests 总数、--threads 线程数、--warmup 预热数）
$url = "http://127.0.0.1:8080/"
build\windows\x64\release\bench_net.exe     --url=$url --requests=20000 --threads=1 --warmup=500
build\windows\x64\release\bench_net.exe     --url=$url --requests=20000 --inflight=32 --warmup=500
build\windows\x64\release\bench_curl.exe    --url=$url --requests=20000 --threads=1 --warmup=500
build\windows\x64\release\bench_httplib.exe --url=$url --requests=20000 --threads=1 --warmup=500
```

`bench_net` 额外选项：

* `--inflight=N`：异步在途模式（N 个请求同时在途，HTTP/1.1 连接池自动扩容）；
* `--timeout=ms`：请求超时（默认 20000；0 表示不超时）；
* `--post=N`：只测 `PostTask` 生产者→网络线程的往返开销。

## 结果（Windows 11 / x64，clang-cl + VS2022，Release，本机 loopback）

服务端单线程 libuv；每项跑 3 轮取中位数。

### 2 字节响应（20000 请求）

| 客户端 | 1 线程 | 4 线程 | 8 线程 |
|--------|-------:|-------:|-------:|
| NetworkService（同步 Execute） | 25.1k req/s | 51.0k req/s | 52.3k req/s |
| **NetworkService（异步，inflight=32）** | **58.8k req/s** | — | — |
| libcurl 8.21（easy，连接复用） | 30.7k req/s | 65.5k req/s | 66.4k req/s |
| cpp-httplib 0.53 | 32.3k req/s | 64.6k req/s | 65.2k req/s |

### 64 KiB 响应（2000 请求）

| 客户端 | 1 线程 | 4 线程 |
|--------|-------:|-------:|
| NetworkService（同步 Execute） | 9.6k req/s / 601 MB/s | 14.5k req/s / 904 MB/s |
| **NetworkService（异步，inflight=32）** | **40.2k req/s / 2514 MB/s** | — |
| libcurl 8.21 | 20.6k req/s / 1288 MB/s | 41.3k req/s / 2579 MB/s |
| cpp-httplib 0.53 | 17.0k req/s / 1062 MB/s | 36.4k req/s / 2278 MB/s |

### 解读

* **同步 `Execute`** 每次请求都有「生产者→网络线程」和「网络线程→生产者」两次
  跨线程唤醒（实测空任务往返约 3 µs），因此单线程比纯单线程库（libcurl /
  cpp-httplib）低约 20%；多线程时受单个网络线程处理能力限制，停留在 ~52k。
* **异步在途模式**（XHR 实际使用的路径）单线程即可达到 **58.8k req/s**，超过
  libcurl / cpp-httplib 的单线程，接近它们 4–8 线程的水平。
* **大响应**：同步路径需要把 body 收进 `HttpResponse`，多一次缓冲/搬运，64 KiB
  下约 600 MB/s；异步模式 2.5 GB/s，与 libcurl 4 线程持平，超过 cpp-httplib。
* 高吞吐场景请用异步 `Send`；`Execute` 更适合低并发、简单同步逻辑。

## 本轮针对性能的修改

| 修改 | 效果 |
|------|------|
| 每源空闲连接上限 32 → 256 | 32+ 并发在途时不再反复建连：2000 请求的 `h1_created` 从 704 降到 64 |
| 每请求 uv timer → 10ms 统一 tick + 最小堆 | 去掉每请求两次定时器队列操作；同步吞吐约 +4% |
| HTTP/1.1 请求序列化：去掉中间 header vector、每个头名的 `LowerAscii` 临时串 | 同步吞吐约 +4% |
| `HttpRequest::onload_owned`（可移动回调） | `Execute` 不再复制响应体；64 KiB 同步 490 → 601 MB/s |
| （前一轮）ALPN 协商为 http/1.1 时清理 h2 占位条目 | 修复第二次请求永久排队（baidu 场景 >14s → 77ms） |

> 数据随机器/系统负载波动约 ±10%，对比时请在同一时段、同一服务端上交替运行。
