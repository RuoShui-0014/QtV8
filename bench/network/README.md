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
* `--urls=a,b,c`：多 origin 轮询（配合同一进程的 `--net-threads` 验证分片）；
* `--net-threads=N`：网络线程分片数（`NetworkService::SetNetworkThreads`）；
* `--thread-affinity=1`：同步模式下每个客户端线程固定一个 URL（避免多线程同时
  打同一 origin 造成连接池抖动）；
* `--discard=1`：丢弃响应体（只收状态码/头部）；
* `--no-reuse=1`：每个请求新建连接（测 TLS 握手/会话恢复）；
* `--tls-session=0/1`：是否启用 TLS 会话恢复（默认 1）；
* `--http-version=3`：走 HTTP/3（QUIC，配合 aioquic 本地服务端）；
* `--timeout=ms`：请求超时（默认 20000；0 表示不超时）；
* `--post=N`：只测 `PostTask` 生产者→网络线程的往返开销。

## 结果（Windows 11 / x64，clang-cl + VS2022，Release，本机 loopback）

服务端单线程 libuv；每项跑 3 轮取中位数。

### 2 字节响应（20000 请求）

| 客户端 | 1 线程 | 4 线程 | 8 线程 |
|--------|-------:|-------:|-------:|
| NetworkService（同步 Execute） | 29.9k req/s | 50.1k req/s | 52.4k req/s |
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

### HTTP/3 小响应（aioquic loopback，5000 请求）

服务端为单进程 aioquic（Python），结果受服务端 CPU 限制，主要用于客户端回归。
3000 请求时服务端 CPU 约 360ms、客户端约 140ms；4 MiB 响应客户端 CPU 约
78ms，服务端 CPU 约 641ms、墙钟约 5s，瓶颈同样在 Python 服务端。

| 配置 | 优化前 | 优化后 |
|------|-------:|-------:|
| `--http-version=3 --inflight=64` | 2.48k req/s | **3.84k req/s** |
| `--http-version=3 --inflight=128` | 请求上限 64，无法稳定运行 | **3.85k req/s** |

本轮 QUIC 优化：

- 发送路径去掉 `OnPacketsOut -> SendOutgoing -> UdpSend` 的两次 `std::string` 拷贝；
- H3 请求头从「每个头 3 个 string」改为单一 `header_buf + span`，大幅减少小分配；
- QUIC 并发上限从 active+waiting=64 改为 active=256 / waiting=1024，`inflight=128` 不再卡死；
- `RequestState` 池化：完成/取消的请求复用状态与 `header_buf` 容量，减少每请求 new/delete。

### 解读

* **同步 `Execute`** 每次请求都有「生产者→网络线程」和「网络线程→生产者」两次
  跨线程唤醒（实测空任务往返约 3 µs），因此单线程比纯单线程库（libcurl /
  cpp-httplib）低约 20%；多线程时受单个网络线程处理能力限制，停留在 ~52k。
* **异步在途模式**（XHR 实际使用的路径）单线程即可达到 **58.8k req/s**，超过
  libcurl / cpp-httplib 的单线程，接近它们 4–8 线程的水平。
* **大响应**：同步路径需要把 body 收进 `HttpResponse`；`--discard=1` 时跳过
  body 缓冲，64 KiB 从 ~600 MB/s 提升到 ~1 GB/s；异步模式 2.5 GB/s，与
  libcurl 4 线程持平，超过 cpp-httplib。
* 高吞吐场景请用异步 `Send`；`Execute` 更适合低并发、简单同步逻辑。

### 多 origin 分片（`--net-threads`）

`Send` 按 `scheme://authority` 哈希把请求固定到一个分片；同一 origin 仍复用
同一连接池。用 4 个本地服务端（4 个 origin）+ `--urls` 实测：

| 场景 | 1 个网络线程 | 8 个网络线程 |
|------|------------:|------------:|
| 异步 inflight=32，4 origin | 55k req/s | **120k req/s** |
| 同步 4 线程 + 每线程固定 origin | 25k（单分片约 1 个 origin） | **78k req/s** |

> 同步模式若多个客户端线程轮询打同一个 origin，会同时在连接池上建/取连接，
> 吞吐反而被压到 ~50k；这是基准的访问模式问题，用 `--thread-affinity=1` 或
> 真实的多 origin 负载即可避免。

### 指纹一致性测试（`fingerprint_test`）

```powershell
xmake build -P . -y fingerprint_test
build\windows\x64\release\fingerprint_test.exe              # 离线导出全部画像
build\windows\x64\release\fingerprint_test.exe --parse=hello.bin      # 解析真实 ClientHello
build\windows\x64\release\fingerprint_test.exe --parse-h2=h2.bin      # 解析真实 h2 帧
build\windows\x64\release\fingerprint_test.exe --http1=http://127.0.0.1:8080/
build\windows\x64\release\fingerprint_test.exe --h2=https://127.0.0.1:8443/
```

抓真实浏览器（本机 Edge/Chrome，headless）：
```powershell
node capture_tls.js edge_hello.bin        # 输出 PORT，然后让浏览器访问该端口
node capture_h2.js edge_h2.bin cert.pfx   # 需要自签 PFX（见 TLS 会话恢复一节）
node capture_http1.js edge_http1.json     # 普通 HTTP 请求头顺序
```

实测（Edge 146 / Chromium 146）：

| 项目 | 模拟结果 | 真实 Edge | 结论 |
|------|----------|-----------|------|
| TLS JA4 | `t13d1516h2_8daaf6152771_d8a2da3f94cd` | 同左 | 一致 |
| TLS 密码套件/分组/sigalgs/ALPS/key_share | 与画像定义一致 | 同左 | 一致 |
| HTTP/2 Akamai | `1:65536;2:0;4:6291456;6:262144\|15663105\|0\|m,a,s,p` | 同左 | 一致 |
| HTTP/2 头顺序 | `:method,:authority,:scheme,:path,sec-ch-ua,...,priority` | 同左 | 一致 |
| HTTP/1.1 头顺序/大小写 | `Host, Connection, sec-ch-ua*, Upgrade-Insecure-Requests, User-Agent, ...` | 同左 | 一致 |

> 扩展顺序和 GREASE 值每连接随机（Chrome 也一样），因此比较 JA4/Akamai 而不是
> 逐字节比较 ClientHello；UA / Client Hints 版本与 `Accept-Language` 是画像固定
> 值，目标浏览器版本/区域不同时会有预期差异。真实浏览器访问 IP 字面量时不发
> SNI（本客户端同样如此），JA4 扩展计数会少一个，属正常行为。



### HTTP/3（QUIC）测试

需要 Python 本地服务端（`pip install aioquic`）：

```powershell
python aioquic_server.py 0           # 输出 PORT
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/
# 顺序复用：3 个请求应只握手一次
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-repeat=3
# 强制每个请求新建连接
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-repeat=3 --h3-no-reuse
# 新建连接时尝试 TLS 会话恢复（1-RTT；服务端拒绝会自动回退）
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-repeat=3 --h3-no-reuse --h3-session
# 首个请求完成后切换本地 UDP 端口，验证连接迁移/NAT rebinding
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-repeat=3 --h3-migrate
# MASQUE CONNECT-UDP 握手探针（本地 aioquic 接受 CONNECT 并回 200）
build\windows\x64\release\masque_test.exe --proxy=127.0.0.1:<port> --target=example.com:443
# 同一连接上的并发多路复用
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-concurrent=4
# 单请求超时取消，验证不影响同连接上的其它请求
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-mixed
# SOCKS5 UDP 代理（另开终端）
python socks5_udp_proxy.py 0
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-proxy=socks5://127.0.0.1:<proxy-port>
# 公网
build\windows\x64\release\fingerprint_test.exe --h3=https://www.cloudflare.com/ --h3-repeat=3
```

预期：`success=1 status=200 protocol=h3 alpn=h3`。本地 aioquic 响应 `body=2`，
Cloudflare 实测 `body≈1.3 MB`；`--h3-repeat=3` 时服务端只出现一次
`HandshakeCompleted`，请求流 ID 为 0/4/8，客户端输出
`[h3-stats] quic_created=1 quic_reused=2`。`--h3-concurrent=4` 输出
`ok=4/4 quic_created=1 quic_reused=4`；`--h3-mixed` 输出
`slow_ok=0 slow_timeout=1 fast_ok=1 quic_created=1 quic_reused=2`。
加 `--h3-proxy=socks5://127.0.0.1:<proxy-port>` 后同样应得到
`status=200`，`--h3-no-reuse` 时每个请求各自完成 SOCKS5 UDP ASSOCIATE。
公网 Cloudflare 已恢复：3 个顺序请求 `status=200`、`body≈1.3 MB`、
`quic_created=1 quic_reused=2`。`--h3-session` 时 Cloudflare 第二次握手可
`RESUMED_OK`（服务器支持 ticket 时）；本地 aioquic 的 ticket 被接受时服务端输出
`HSK resumed= True early= True`，表示 0-RTT early data 被接受，请求仍然
`status=200`。`--h3-migrate` 时服务端打印两次不同的 `PEER` 端口，后续请求
仍成功。`masque_test` 期望服务端打印 `MASQUE_CONNECT ... connect-udp`，客户端
收到 `HTTP/1.1 200 OK`。

服务端会打印对端 QUIC transport parameters（`TP ...`）。用 Edge 抓 Chrome
基准：

```powershell
msedge.exe --headless=new --disable-gpu --ignore-certificate-errors `
  --enable-quic --origin-to-force-quic-on=127.0.0.1:<port> `
  --user-data-dir=%TEMP%\edge-quic-test https://127.0.0.1:<port>/
```

`quic_client` 的 QUIC transport parameters 已与抓到的 Edge TP 对齐（流量窗口、
流上限、`max_udp_payload_size`、零长度 initial SCID、无
`active_connection_id_limit`、`version_information=chosen 1 + [GREASE,1]`、
`max_datagram_frame_size=65536`）；GREASE 值每连接随机。服务端也会打印
`CH`/`CH_OTHER`：客户端 QUIC TLS ClientHello 已对齐 Edge 的密码套件、分组
`[4588,29,23,24]`、ALPS（17613）、ECH（65037）、compress_certificate（27）和
完整 sigalgs（含 `0x0201`）。详见
[src/network/README.md §12](../../src/network/README.md#L416)。

### 1xx Early Hints 回归

本地服务端先发 `103 Early Hints`、50ms 后再发 `200`：

```powershell
node h1_hints_server.js   # 输出 PORT
build\windows\x64\release\fingerprint_test.exe --http1=http://127.0.0.1:<port>/
node h2_hints_server.js   # 需要 cert.pfx
build\windows\x64\release\fingerprint_test.exe --h2=https://127.0.0.1:<port>/
```

预期两者都是 `status=200`；HTTP/2 流在只有 1xx、没有最终响应头时会返回
「HTTP/2 响应缺少最终响应头」错误。

### TLS 会话恢复（`--no-reuse --tls-session`）

本地 HTTPS 服务端（`tls_server.js`，Node + 自签 PFX，TLS 1.2，200 请求、每请求
新建连接）：

| 客户端/配置 | req/s | avg | p50 |
|-------------|------:|----:|----:|
| NetworkService，`--tls-session=0`（全握手） | 942 | 1.060 ms | 1.046 ms |
| NetworkService，`--tls-session=1`（恢复） | **1906** | **0.524 ms** | **0.529 ms** |
| libcurl 8.21（`FRESH_CONNECT`，自带会话缓存） | 1045 | 0.956 ms | 0.660 ms |

真实网络（baidu，TLS 1.3，6 次建连）：`--tls-session=1` 统计
`tls_handshakes=1 tls_resumed=6`，即只有第一次完整握手。真实站点 RTT 主导，
恢复带来的总耗时差异不明显；本地 TLS1.2 基准能看到约 2× 提升。

生成自签证书（PowerShell，仅本机测试用）：

```powershell
$cert = New-SelfSignedCertificate -DnsName localhost,127.0.0.1 `
    -CertStoreLocation Cert:\CurrentUser\My -NotAfter (Get-Date).AddYears(1)
$pwd = ConvertTo-SecureString -String benchpass -Force -AsPlainText
Export-PfxCertificate -Cert $cert -FilePath cert.pfx -Password $pwd
```

然后 `node tls_server.js`，用其输出的端口跑 `bench_net --url=https://127.0.0.1:<port>/ --no-reuse=1`。

> 注意：Node 的本地 TLS 1.3 服务端在“响应后立刻断开”的模式下没有给客户端留下
> 可恢复的 ticket；TLS 1.3 的 resumption 用真实站点验证（上面 baidu 用例）。
> `tls_server.js` 默认限制 TLS1.2 以保证本地结果可复现。


## 本轮针对性能的修改

| 修改 | 效果 |
|------|------|
| 每源空闲连接上限 32 → 256 | 32+ 并发在途时不再反复建连：2000 请求的 `h1_created` 从 704 降到 64 |
| 每请求 uv timer → 10ms 统一 tick + 最小堆 | 去掉每请求两次定时器队列操作；同步吞吐约 +4% |
| HTTP/1.1 请求序列化：去掉中间 header vector、每个头名的 `LowerAscii` 临时串 | 同步吞吐约 +4% |
| `HttpRequest::onload_owned`（可移动回调） | `Execute` 不再复制响应体；64 KiB 同步 490 → 601 MB/s |
| `HttpRequest::discard_body` | 64 KiB 同步 601 MB/s → ~1 GB/s（不缓冲 body） |
| `Http1Parser` 对象池 + 保留 header vector 容量 | 减少每请求 new/delete（吞吐在噪声内） |
| 多网络线程分片 `SetNetworkThreads(N)` | 4 origin + 8 线程：异步 55k → 120k req/s；同步固定 origin 78k |
| 自适应自旋（5–40 µs，按上次等待收敛） | 同步单线程 25.1k → 29.9k req/s（p50 37 → 30 µs），4/8 线程持平 |
| PoolKey 免临时小写串、端口 `to_chars` | 减少每请求分配（吞吐在噪声内） |
| TLS 会话恢复（TLS1.2/1.3） | 本地 TLS1.2 每请求新建连接：942 → 1906 req/s（avg 1.06 → 0.52 ms） |
| （前一轮）ALPN 协商为 http/1.1 时清理 h2 占位条目 | 修复第二次请求永久排队（baidu 场景 >14s → 77ms） |

> 数据随机器/系统负载波动约 ±10%，对比时请在同一时段、同一服务端上交替运行。
