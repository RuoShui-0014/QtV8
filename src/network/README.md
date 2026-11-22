# src/network —— 网络层

本目录的 HTTP 栈只有 `NetworkService`（libcurl 实现已移除），另有 WebSocket：

| 组件 | 底层 | 用途 |
|------|------|------|
| `NetworkService`（`network_service.*`） | **libuv + BoringSSL** | HTTP/1.1 + HTTP/2，浏览器指纹模拟、连接复用 |
| `WebSocketServer` / `WebSocketClient` | libwebsockets + libuv | DevTools / 通用 WebSocket |

Linux 上 `src/cro_network` 的 cronet 兼容层也直接使用 `NetworkService`。
本文件只讲 `NetworkService`。

## 1. 能力

* `http://` / `https://`，TLS 由 BoringSSL 完成，ALPN 协商 `h3` / `h2` / `http/1.1`
* HTTP/1.1：chunked、content-length、close-delimited、1xx 中间响应、trailer
* HTTP/2（**nghttp2**）：多路复用、SETTINGS/WINDOW_UPDATE、HPACK、流量控制、
  PING/GOAWAY/RST_STREAM 全部由 nghttp2 处理；本模块只配置指纹相关的连接前言与
  请求头顺序
* **HTTP/3（QUIC，lsquic）**：`http_version=3` / `enable_http3=true`，TLS 1.3 +
  H3/QPACK，支持 GET/POST；同源请求共享一条 QUIC 连接并**并发多路复用**，
  单个请求超时/取消只关闭自己的 stream；DNS 异步解析；QUIC transport
  parameters / TLS ClientHello 已按 Edge 实测对齐
* **连接复用**：HTTP/1.1 keep-alive 池 + HTTP/2 共享连接 + HTTP/3 多路复用，
  同源请求不再重复 TCP/TLS/QUIC 握手
* 响应解压：gzip / deflate / **br** / zstd
* 浏览器画像：`chrome`、`chrome_120`、`firefox`、`safari`，也可注册自定义画像
* **代理**：`http://` 代理（明文 absolute-form / HTTPS CONNECT 隧道）与
  `socks5://` 代理（用户名密码认证），支持连接复用与 h2（隧道内正常协商）
* 重定向（含 303/301/302 的 POST→GET）、超时、取消、统计（含连接复用计数）
* TLS 指纹（JA3/JA4）与 HTTP/2 指纹（Akamai）可配置、可离线验证

## 2. 与真实浏览器对比（实测）

### 2.1 完全对齐：Chrome 131–149

用 `https://tls.peet.ws/api/all` 校验，本客户端发出的握手被服务端识别为：

| 项目 | 本客户端 | 真实 Chrome 131–149 |
|------|----------|----------------------|
| JA4 | `t13d1516h2_8daaf6152771_d8a2da3f94cd` | **完全相同** |
| JA4_a | 15 个密码套件 / 16 个扩展 / h2 | 相同 |
| JA4_b（密码套件排序哈希） | `8daaf6152771` | 相同 |
| JA4_c（扩展 + sigalgs） | `d8a2da3f94cd` | 相同 |
| 密码套件顺序 | 15 个，Chrome 顺序（TLS1.3 在前） | 相同 |
| 扩展集合 | 16 个真实扩展 + 2 个 GREASE | 相同 |
| GREASE 位置 | 扩展首、尾各一个 | 相同（Chrome 也是首尾） |
| supported_groups | `11ec/001d/0017/0018`（ML-KEM 在前） | 相同 |
| signature_algorithms | 8 个 `kVerifyPrefs`（0403,0804,0401,0503,0805,0501,0806,0601） | 相同 |
| key_share | GREASE + `11ec`(1216B) + `001d`(32B) | 相同 |
| ALPS | 0x44cd，负载 = 24 字节 h2 SETTINGS | 相同 |
| 证书压缩 | `compress_certificate=[brotli]` | 相同 |
| HTTP/2 Akamai | `1:65536;2:0;4:6291456;6:262144\|15663105\|0\|m,a,s,p` | 相同 |
| Akamai 哈希 | `52d84b11737d980aef856699f885ca86` | 相同 |
| HTTP/1.1 头顺序/大小写 | `Host, Connection, sec-ch-ua*, Upgrade-Insecure-Requests, User-Agent, ...` | 相同（本轮修正） |

> 验证方式（2026-11）：`bench/network/fingerprint_test` 离线导出 ClientHello/h2
> 帧；并对真实 **Edge 146（Chromium 146，落在 Chrome 131–149 目标区间）** 抓包
> （`capture_tls.js` / `capture_h2.js` / `capture_http1.js`）。TLS JA4、H2 Akamai、
> HTTP/1.1 头顺序逐项一致；UA / Client Hints 版本、`Accept-Language` 等值按画像
> 固定，和真实浏览器的版本/区域设置不同属于预期。

> JA4_c 的确定方式：`sha256(排序后扩展(去掉 SNI/ALPN) + "_" + 按线上顺序的 sigalgs)`
> 取前 12 位；用 Chrome 150 的公开 JA4 `…_806a8c22fdea` 反推出 Chrome 150+
> 的 sigalgs = ML-DSA 三件套 + 上述 8 个。Chrome 146 QUIC 实测还带末尾
> `0x0201`（共 9 个），本客户端的 QUIC 画像按 Edge 实测保留这 9 个。

### 2.2 无法完全对齐：Chrome 150+

| 差异 | 原因 | 现状 |
|------|------|------|
| `signature_algorithms` 缺 ML-DSA（0x0904/0905/0906） | BoringSSL 2025.11 的 `SSL_CTX_set_verify_algorithm_prefs` **拒绝未知算法**（实测返回 0） | Chrome 150+ 的 JA4_c 无法复现；UA 建议保持 131–149 |
| `trust_anchors`（0xca34） | BoringSSL 已提供 `SSL_set1_requested_trust_anchors(ssl, nullptr, 0)` | 已支持（`TlsFingerprint::trust_anchors`），Chrome 152+ 才需要 |
| 扩展顺序分布 | Chrome 固定 GREASE 首尾、打乱中间；BoringSSL 的 `permute_extensions` 是整体洗牌 | JA4 排序后无影响；JA3 值每次都不同（和 Chrome 一样） |

### 2.3 近似对齐：Firefox / Safari

Firefox/Safari 画像用于「非 Chrome」场景，**不等于**真实浏览器：

* Firefox 缺 `record_size_limit`(0x001c)、`delegated_credentials`(0x0022) 等
  BoringSSL 未暴露的扩展（实测 JA4 `t13d1715h2_…`，真实 FF157 为 `t13d1517h2_…`）。
* Safari 的 3DES 密码套件已被 BoringSSL 移除，扩展集合也略少。

### 2.4 用户态无法模拟的部分

* **TCP/IP 栈指纹（p0f）**：TTL/窗口/MSS/时间戳由操作系统决定。在 Windows 上
  模拟 Chrome/Windows 是一致的；在 Linux 上冒充 Windows Chrome 会被识别。
* **ClientHello 分片/记录边界、TCP 分段合并**：受内核与写缓冲影响，只能分布上接近。
* **ECH grease 的 payload 字节**：BoringSSL 生成的 GREASE 内容与 Chrome 不同
  （不影响 JA3/JA4/Akamai，但 peetprint 这类逐字段工具能看到）。
* **按资源类型区分的请求头**：当前只模拟导航请求（document）的头集合；图片/脚本/
  worker 的 `sec-fetch-dest`、`priority`、`sec-ch-ua` 组合不同。
* **JS 层指纹**（Canvas/WebGL/Audio…）：本模块不涉及。

## 3. 性能与常见网络库对比

基准工程见 [`bench/network/README.md`](../../bench/network/README.md)：本地 libuv 单线程 HTTP/1.1 服务端 + 三个客户端（NetworkService / libcurl / cpp-httplib），同一台机器、同一个服务端交替运行，每项 3 轮取中位数。

环境：Windows 11 / x64、clang-cl + VS2022、Release、本机 loopback，20000 请求（64 KiB 场景 2000 请求）。

### 3.1 小响应（2 B）

| 客户端 | 1 线程 | 4 线程 | 8 线程 |
|--------|-------:|-------:|-------:|
| NetworkService（同步 Execute） | 29.9k req/s | 50.1k req/s | 52.4k req/s |
| **NetworkService（异步，inflight=32）** | **58.8k req/s** | — | — |
| libcurl 8.21（easy，连接复用） | 30.7k req/s | 65.5k req/s | 66.4k req/s |
| cpp-httplib 0.53 | 32.3k req/s | 64.6k req/s | 65.2k req/s |

### 3.2 大响应（64 KiB）

| 客户端 | 1 线程 | 4 线程 |
|--------|-------:|-------:|
| NetworkService（同步 Execute） | 9.6k req/s / 601 MB/s | 14.5k req/s / 904 MB/s |
| **NetworkService（异步，inflight=32）** | **40.2k req/s / 2514 MB/s** | — |
| libcurl 8.21 | 20.6k req/s / 1288 MB/s | 41.3k req/s / 2579 MB/s |
| cpp-httplib 0.53 | 17.0k req/s / 1062 MB/s | 36.4k req/s / 2278 MB/s |

### 3.3 解读

* 同步 `Execute` 每次请求有「生产者→网络线程」和「网络线程→生产者」两次跨线程唤醒（空任务往返约 3 µs）；自适应自旋后单线程已接近 libcurl/cpp-httplib（29.9k vs 30.7k/32.3k），多线程受单个网络线程处理能力限制，约 50k req/s。
* 异步在途模式（XHR 实际走的路径）单线程 58.8k req/s，高于 libcurl / cpp-httplib 单线程，接近它们 4–8 线程的水平。
* 64 KiB 响应下同步路径需要把 body 收进 `HttpResponse`，约 600 MB/s；异步 2.5 GB/s，与 libcurl 4 线程持平，超过 cpp-httplib。
* 高吞吐场景请使用异步 `Send`；`Execute` 更适合低并发、简单同步逻辑。

### 3.4 本轮优化

* 每源空闲连接上限 32 → 256：32+ 并发在途时不再反复建连（2000 请求的 `h1_created` 从 704 降到 64）。
* 请求超时从「每请求一个 uv timer」改为 10 ms 统一 tick + 最小堆：去掉每请求两次定时器队列操作，同步吞吐约 +4%。
* HTTP/1.1 请求序列化不再构造中间 header vector、不再为每个头名做 `LowerAscii` 临时字符串，约 +4%。
* 新增 `HttpRequest::onload_owned`（可移动回调）：`Execute` 不再复制响应体，64 KiB 同步 490 → 601 MB/s。
* 新增 `HttpRequest::discard_body`：只关心状态码/头部时跳过 body 缓冲，64 KiB 同步 601 MB/s → ~1 GB/s。
* 默认 UA 改为发送时填充（`kDefaultUserAgent`），省掉每个 `HttpRequest` 构造时的长字符串分配；`send_default_user_agent=false` 可完全不发。
* TLS 会话恢复（TLS 1.2 session id / TLS 1.3 ticket）默认开启：本地 TLS1.2「每请求新建连接」场景 **942 → 1906 req/s**（avg 1.06 → 0.52 ms），超过 libcurl 的 1045 req/s；`HttpRequest::enable_tls_session_cache` 可关闭，`GetStats().tls_handshakes/tls_resumed` 可观测。
* 同步等待改为自适应自旋（5–40 µs，按上次实际等待收敛）：单线程 25.1k → **29.9k req/s**，p50 37 → 30 µs；高延迟网络下会自动退回短自旋，避免空转。
* `PoolKey` 不再生成临时小写字符串、端口用 `to_chars`，减少每请求分配。
* `RequestContext` 池化评估后未采用：外层 `make_shared` 只占每请求开销很小一部分，而 `Send` 在调用线程分配、需要跨线程 freelist 锁，收益不抵同步成本。
* TLS 1.3 0-RTT 未启用（有重放风险，且需要服务端支持）；会话恢复已覆盖主要握手收益。
* `Http1Parser` 对象池（保留 header vector 容量）：减少每请求 new/delete。
* 新增多网络线程分片 `SetNetworkThreads(N)`（默认 1，Start 前设置）：按 origin 哈希固定分片；4 origin + 8 分片时异步 55k → 120k req/s，同步固定 origin 78k。
* （前一轮）ALPN 协商为 http/1.1 时清理 h2 占位条目：修复同源第二次请求永久排队。

## 3.5 代理

`HttpRequest::proxy` 支持：

| 形式 | 说明 |
|------|------|
| `http://host:port` | HTTP 代理。`http://` 目标用 absolute-form 请求；`https://` 目标先发 `CONNECT host:port` 建隧道再 TLS |
| `http://user:pass@host:port` | Basic 认证（`Proxy-Authorization`）；用户名/密码可做 `%xx` 转义 |
| `socks5://host:port` / `socks5h://...` | SOCKS5（RFC 1928），支持 IPv4/IPv6/域名目标；目标域名交给代理解析 |
| `socks5://user:pass@host:port` | SOCKS5 用户名密码认证（RFC 1929） |
| 空 | 直连（默认） |

```cpp
net::HttpRequest request;
request.url = "https://example.com/";
request.proxy = "http://user:pass@127.0.0.1:8080";  // 或 socks5://...
const net::HttpResponse response = service.Execute(std::move(request));
```

实现要点：

* 代理连接与目标解耦：`TlsClientOptions` 增加 `connect_host/connect_port`（TCP 连到代理）
  与 `proxy_mode`（SOCKS5 / HTTP CONNECT）；TLS 的 SNI/证书校验仍是目标主机。
* HTTP CONNECT 与 SOCKS5 握手在 `TlsClient` 内完成（握手期间的字节不会进入 TLS/HTTP 解析），
  握手成功后复用原有的 TLS/HTTP/2 代码路径。
* 连接池 key 包含代理（类型/主机/端口/用户名），避免直连与代理连接混用；明文 HTTP 代理
  连接可 keep-alive 复用。
* Linux 的 cro_network 兼容层会把 `CronetClient::SetProxy()` 映射到每个请求的 `proxy`。

限制：

* 不支持 `https://` 代理（需要 TLS-in-TLS），解析时会明确报错。
* 不支持 PAC / 自动代理、代理链；SOCKS4 不支持。
* 计时字段中，代理握手时间计入 `tls_time_ms`（DNS/TCP 仍是到代理的耗时）。

## 4. 文件索引

| 文件 | 职责 |
|------|------|
| `network_service.{h,cpp}` | 对外 API：`Start/Stop/Send/Cancel/Execute/SetReuseConnections`，请求状态机、重定向、超时、解压、连接池 |
| `network_thread.{h,cpp}` | 网络服务线程：独立 `uv_loop` + 任务队列 + 延时任务，跨线程投递 |
| `tls_client.{h,cpp}` | libuv TCP + 内存 BIO 驱动 TLS 传输（DNS 缓存/连接/读写/关闭/复用） |
| `tls_engine.{h,cpp}` | BoringSSL 握手与加解密（不碰 socket，可离线测试指纹；SSL_CTX 缓存） |
| `tls_fingerprint.{h,cpp}` | TLS 指纹结构、ClientHello 解析、JA3/JA4、预设与 BoringSSL 应用逻辑 |
| `h2_fingerprint.{h,cpp}` | HTTP/2 指纹（SETTINGS 顺序/值、WINDOW_UPDATE、PRIORITY、伪头顺序） |
| `h2_connection.{h,cpp}` | HTTP/2 连接：nghttp2 会话封装（指纹前言、请求/响应/流回调） |
| `http1_parser.{h,cpp}` | HTTP/1.x 响应解析（**llhttp** xmake 包；本类只做回调落盘、1xx/无 body/close-delimited 语义与大小限制） |
| `content_decoder.{h,cpp}` | gzip/deflate/br/zstd 流式解压 |
| `browser_profile.{h,cpp}` | TLS + H2 + 默认请求头的组合画像 |
| `http.{h,cpp}` | 公共数据类型（`HttpRequest`/`HttpResponse`/`Url`/有序 `HttpHeaders`） |
| `proxy.h` | 代理配置解析（http/socks5、认证、连接池 key） |
| `atomic_wait.h` | 原子标志等待/唤醒（WaitOnAddress / futex） |

HPACK 与 HTTP/2 帧编解码全部交给 nghttp2（xmake 包），不再维护自研实现。

## 5. 架构

```
NetworkService（任意线程调用 Send/Execute）
   └── NetworkThread：独立线程 + uv_loop + 任务队列（所有 I/O 与协议都在这里）
         ├── 连接池：HTTP/1.1 keep-alive 池 + HTTP/2 共享连接（同源复用）
         └── TlsClient：uv_getaddrinfo（带 DNS 缓存）→ uv_tcp_connect → TLS 握手/读写
               └── TlsEngine：BoringSSL（内存 BIO + SSL_CTX 缓存，可离线跑出 ClientHello）
               ├── Http1Parser（http/1.1）→ ContentDecoder → HttpResponse
               └── H2Connection（h2）：nghttp2 会话（帧/HPACK/流量控制/多路复用）
```

线程约定：

* `Start()` / `Stop()` / `Send()` / `Cancel()` / `PostTask()` /
  `SetReuseConnections()` 可在任意线程调用。
* `HttpRequest` 上的所有回调都在**服务线程**执行；要回到宿主线程（Node isolate、
  UI 线程等）请在回调里自行 `PostTask`。
* 请求对象由服务持有，`Cancel()` 之后仍会收到 `onabort` + `onloadend`。

## 6. 快速上手

同步执行（内部阻塞调用线程，适合脚本/测试，不要在服务线程里用）：

```cpp
#include "network/network_service.h"

net::NetworkService service;
service.Start();

net::HttpRequest request;
request.url = "https://tls.peet.ws/api/all";
request.browser_profile = "chrome";   // 同时套用 TLS/H2 指纹与默认头
request.timeout_ms = 20000;
net::HttpResponse response = service.Execute(std::move(request));
// response.success / status_code / body / protocol("h2") / tls_ja3 / alpn
service.Stop();
```

回调方式：

```cpp
net::HttpRequest request;
request.url = "https://example.com/";
request.browser_profile = "chrome";
request.onloadstart = [](const net::ResponseStartInfo& info) { /* 状态码/响应头 */ };
request.onprogress  = [](const char* data, size_t size) { /* 增量 body */ };
request.onload      = [](const net::HttpResponse& response) { /* 完成 */ };
request.onerror     = [](const std::string& error) { /* 失败 */ };
request.ontimeout   = []() {};
request.onabort     = []() {};
request.onloadend   = []() {};
const auto id = service.Send(std::move(request));
// service.Cancel(id);
```

自定义画像（TLS/H2 指纹对象由服务持有拷贝）：

```cpp
net::TlsFingerprint tls = net::tls_fingerprints::Chrome();
tls.name = "my_chrome";
tls.cipher_suites = {0x1301, 0x1302, 0x1303, 0xc02b, 0xc02f};  // 自定义密码顺序
net::H2Fingerprint h2 = net::h2_fingerprints::Chrome();
h2.name = "my_chrome";

service.RegisterBrowserProfile("my_chrome", tls, h2, "MyUA/1.0",
                               net::browser_profiles::Chrome().headers);
request.browser_profile = "my_chrome";
```

## 7. TLS 指纹

`TlsFingerprint`（`tls_fingerprint.h`）的字段分两类：

* **会真正作用到 ClientHello**：`cipher_suites`（有序、经
  `SSL_set_strict_cipher_list`）、`supported_groups` / `key_share_groups`
  （`SSL_set1_group_ids` / `SSL_set1_client_key_shares`）、`signature_algorithms`
  （`SSL_CTX_set_verify_algorithm_prefs`，与 Chromium 相同）、`alpn`、
  `grease`（`SSL_CTX_set_grease_enabled`）、`permute_extensions`
  （`SSL_set_permute_extensions`，Chrome ≥ M110 开启）、`ech_grease`、
  `ocsp_stapling`、`signed_certificate_timestamp`、`renegotiate_explicit`、
  `trust_anchors`（0xca34，Chrome 152+）、`cert_compression_algorithms`
  （brotli/zlib/zstd，注册解压回调）、`alps` + `alps_codepoint` + ALPS 负载。
* **仅作参考/诊断**：`legacy_version`、`extensions`（目标扩展集合）、
  `expected_ja3`。JA3/JA4 由实际发出的 ClientHello 解析计算（`ja3::ComputeJa3` /
  `ja4::ComputeJa4`）。

预设：

| 名称 | 说明 | 对齐情况 |
|------|------|----------|
| `chrome`（`chrome_131`） | Chrome 131–149 | **JA4 完全一致**（见 §2.1） |
| `chrome_120` | Chrome 120 | X25519Kyber768Draft00（0x6399）+ ALPS 0x4469，近似 |
| `firefox` | Firefox 128/157 | 近似（缺 0x001c/0x0022，见 §2.3） |
| `safari` | Safari 17 | 近似（3DES 被 BoringSSL 移除） |

`HttpRequest` 选择方式：`browser_profile`（画像名）> `tls_profile`（指纹名）>
`tls_fingerprint_id`（1/2/3/4）> 默认 Chrome。设 `browser_profile="none"`
可关闭全部模拟（BoringSSL 默认 ClientHello）。

### 受 BoringSSL 限制的部分

* **扩展顺序**：BoringSSL 只暴露"随机排列"，不能指定顺序、不能添加自定义扩展；
  实测 GREASE 扩展位于首尾、中间洗牌，与 Chrome 的位置一致（顺序本身每连接随机）。
* **HTTP/1.1 头名大小写**：Chrome 在 h1 上用 Title-Case（`Host`/`User-Agent`/
  `Sec-Fetch-*`），但 `sec-ch-ua*` 保持小写；h2 全部小写。本模块已按此输出
  （`AppendHttp1HeaderName`），此前统一小写是错的。
* **HTTP/1.1 `Connection: keep-alive`**：浏览器会发，h1 序列化时补上（h2 禁止）。
* **`Upgrade-Insecure-Requests`**：Chrome 在 http/https 下都会发；此前 http 下被
  跳过，已修正。
* **ML-DSA sigalgs**：`SSL_CTX_set_verify_algorithm_prefs` 拒绝 0x0904/0905/0906，
  因此 Chrome 150+ 的 JA4_c 无法复现。
* **padding（0x0015）**：由 BoringSSL 内部条件决定，Chrome 131+ 实测也不发送。
* **TLS 1.3 密码顺序**：`SSL_CTX` 层面写死（AES-NI 机器为 AES128→AES256→ChaCha）。

## 8. HTTP/2 指纹与多路复用

`H2Fingerprint`（`h2_fingerprint.h`）控制：

* `settings`：**按顺序**序列化的 SETTINGS（Chrome 为 1:65536, 2:0, 4:6291456, 6:262144，
  没有 id 3；Safari 是 3:100, 4:4194304）
* `connection_window_update`：连接级 WINDOW_UPDATE 增量（Chrome 15663105 = 15MB-65535）
* `priorities`：连接建立后立即发出的 PRIORITY 帧（Chrome 不发）
* `headers_with_priority`：请求 HEADERS 帧是否带 PRIORITY 信息（Chrome 带，
  exclusive=1/dep=0/weight=256）
* `pseudo_header_order`：伪头顺序，`m,a,s,p`（Chrome）/ `m,p,a,s`（Firefox）/
  `m,s,p,a`（Safari）
* `header_order`：常规头建议顺序（浏览器默认头按此顺序发送）

`H2Connection` 是 nghttp2 客户端会话的薄封装：帧编解码、HPACK、连接/流窗口、
多路复用都由 nghttp2 处理，本类只负责按指纹顺序提交 SETTINGS/WINDOW_UPDATE、
按伪头顺序提交请求，并把 nghttp2 的回调转成 `StreamCallbacks`。
`response.h2_fingerprint` 会带上期望的 Akamai 指纹，便于日志比对。

1xx 临时响应（100 Continue / 103 Early Hints）不会作为最终响应交付：HTTP/1.1
解析器内部跳过，HTTP/2 在收到最终 HEADERS 前不设置 `headers_delivered`；
101 Switching Protocols 例外，按最终响应返回。若流结束时仍未收到最终响应头，
会返回错误而不是伪造一个 `status=0` 的成功响应。

## 9. 已知限制

* HTTP/2 每个来源最多一条连接（多路复用）；没有实现 0-RTT、服务端推送
  （nghttp2 会拒绝 PUSH_PROMISE）。HTTP/3/QUIC 已支持，见 §12。
* nghttp2 1.70 已把 RFC 7540 的 PRIORITY 帧视为废弃（`nghttp2_submit_priority`
  是 no-op），所以 `H2Fingerprint::priorities` 不再发送、HEADERS 也不带优先级字段。
  Chrome 本身就不发独立 PRIORITY 帧（Akamai 指纹第三段为 0），对齐不受影响；
  Firefox/Safari 画像的优先级细节会与真实浏览器有差异。
* 不支持代理、HTTP 认证、cookie 管理（由上层负责）。
* `verify_ssl` 默认关闭；打开后需要提供
  `ca_file`/`ca_path`，BoringSSL 在 Windows 上不会自动读系统证书库。
* 关闭连接复用时（`SetReuseConnections(false)`）每个请求重新建连。
* HTTP/1.x 解析由 llhttp 负责：它默认拒绝重复 `Content-Length`（即使值相同）、
  chunk 长度溢出等（比手写解析器更严格，与浏览器行为一致）；我们额外放开了
  纯 LF 行结束符与 obs-fold 续行（浏览器同样接受），并在回调里限制单行
  64 KiB、头部块 256 KiB。

## 10. 构建依赖

`xmake.lua` 中新增（均已缓存时无需重新下载）：

```lua
add_requires("boringssl")   -- TLS 引擎
add_requires("brotli")      -- 证书压缩 + br 响应解压
add_requires("zlib")        -- 响应解压 + zlib 证书压缩
add_requires("zstd")        -- 响应解压 + zstd 证书压缩
add_requires("llhttp")      -- HTTP/1.x 响应解析（v9.x）
add_requires("nghttp2")     -- HTTP/2（帧/HPACK/流量控制/多路复用）
add_requires("lsquic_patched") -- HTTP/3（QUIC + H3/QPACK，本地包，见 §12）
```

### ⚠️ 为什么有独立的 `network_tls` / `network_h2` 目标

Node SDK 的 `include/node` 目录里带了一整套 OpenSSL 头文件。若它们排在 BoringSSL
之前被搜索到（target 的 `add_includedirs` 总是排在 package include 之前），
`<openssl/ssl.h>` 会解析成 OpenSSL，`SSL_set1_group_ids` / GREASE / ALPS 等 API
全部不存在。所以 BoringSSL 相关源码（`tls_engine.cpp`、`tls_fingerprint.cpp`）
被拆到 **不加 Node include 的 `network_tls` 目标**，`network` 再依赖它。

`network_h2` 是同样的隔离思路：nghttp2 的 xmake 包在 Windows 上会加编译宏
`ssize_t=int`，而 libuv 的 `uv/win.h` 里有 `typedef intptr_t ssize_t;` —— 同一个
TU 同时包含两者会编译失败。因此 `h2_connection.cpp` 放在不包含 `uv.h` 的
`network_h2` 目标里（传输通过 `WriteCallback` 注入），`network` 再依赖它。

改动这里的 include 结构时，用下面的命令确认 `<openssl/ssl.h>` 来自
`...\packages\b\boringssl\...`：

```powershell
xmake build -y network_tls network_h2
```

## 11. 测试

测试在 v8_dir 模式（用 libuv 包）下运行；node 模式只验证库能编译、插件能链接。

```powershell
xmake f -y -m debug --node_sdk= --v8_dir="E:/src/v8_13.0.245.18/v8"
xmake build -y test_network_h2 test_network_http1 test_network_client

build\windows\x64\debug\test_network_h2.exe       # HTTP/2 回环（nghttp2）：61 checks
build\windows\x64\debug\test_network_http1.exe    # HTTP/1 解析：459 checks
build\windows\x64\debug\test_network_http1.exe --bench  # 解析器 microbenchmark（ns/req）
build\windows\x64\debug\test_network_client.exe   # 指纹（含 JA4/Chrome 逐字段比对）+ 本地端到端 + 代理：137 checks
build\windows\x64\debug\test_network_client.exe --live          # + 真实网络（h2/JA4/Akamai/证书压缩）
build\windows\x64\debug\test_network_client.exe --bench --bench-live --bench-requests=500
```

`test_network_client` 覆盖：

* 三套 TLS 指纹离线驱动（`TlsEngine` 不发网络包就能拿到 ClientHello/JA3/JA4），
  并对 Chrome 画像做逐字段比对：密码套件顺序、扩展集合/数量、GREASE 首尾位置、
  groups、sigalgs、key_share 分组与长度、ALPS/compress_certificate/ECH、
  `JA4 == t13d1516h2_8daaf6152771_d8a2da3f94cd`
* 三套 HTTP/2 Akamai 指纹字符串
* 本地 libuv HTTP/1.1 服务器（keep-alive）：明文、chunked、gzip、302 跳转、404、
  超时、取消、自定义画像请求头、连接复用
* `--live`：真实 https（tls.peet.ws / httpbin / cloudflare，验证 h2、JA4、
  Akamai 哈希、brotli 证书压缩）
* `--bench`：顺序/并发/异步吞吐、64 KiB 吞吐、HTTPS 有/无连接复用对比

## 12. HTTP/3（QUIC）

`QuicClient`（`quic_client.{h,cpp}`）用 **lsquic**（QUIC + TLS 1.3 + QPACK/H3）
加 libuv UDP 实现最小 HTTP/3 客户端：

* 选择方式：`HttpRequest::http_version = 3` 或 `enable_http3 = true`，支持
  `https://` 直连，以及 `socks5://` SOCKS5 UDP ASSOCIATE 代理；HTTP CONNECT
  代理不支持 H3，会返回明确错误而不是静默回退。
* 流程：`NetworkService::StartQuic` 构造 `QuicClient::Options`（host/port/method/
  path/headers/body），lsquic 完成握手后自动建 H3 控制/QPACK 流并创建请求流；
  响应头被 lsquic 转成 HTTP/1 形式，复用现有 `Http1Parser` 解析，所以重定向/
  解压/`response` 语义与 h1/h2 一致。
* **连接复用与多路复用**：`quic_pool` 按 origin 保存连接，同一个 `QuicClient`
  可同时承载多个 H3 请求（每个请求一个客户端发起流，默认上限 64）。新请求在
  握手未完成时先排队；`CancelRequest(stream_id)` 只取消单个请求流，不会关闭
  连接或影响其它并发请求。连接空闲 30s 由 lsquic 关闭，`on_closed` 回调把池
  条目移除。
* **DNS**：使用 `uv_getaddrinfo` 异步解析，不再阻塞网络线程；解析期间请求先
  排队，解析结果返回后自动建连/发流。
* **SOCKS5 UDP 代理**：`request.proxy = "socks5://[user:pass@]host:port"` 时，
  `QuicClient` 先与代理建立 TCP 控制连接，完成 greeting/可选用户名密码认证/
  `UDP ASSOCIATE`，之后每条 QUIC 数据报按 RFC 1928 加上
  `RSV|FRAG|ATYP|DST.ADDR|DST.PORT` 头发给 relay，接收方向去掉头后再交给
  lsquic；TCP 控制连接保持到 QUIC 连接关闭。目标域名仍在本地解析（代理只
  中继 UDP）。
* 结果字段：`response.protocol = "h3"`、`response.alpn = "h3"`；复用请求的
  `connect_time_ms` 为 0。`GetStats()` 提供
  `quic_connections_created/quic_connections_reused` 观测实际建连/复用次数。
* **QUIC transport parameters 已对齐 Edge/Chrome**：用 Edge 146
  `--headless --enable-quic --origin-to-force-quic-on=127.0.0.1:<port>` 访问本地
  aioquic，服务端打印对端 TP 作为基准。当前客户端 TP 与 Edge 形状一致：
  `max_idle_timeout=30000`、`max_udp_payload_size=1472`、
  `initial_max_data=15728640`、`bidi_local/bidi_remote/uni=6291456`、
  `initial_max_streams_bidi=100`、`initial_max_streams_uni=103`、
  `initial_source_connection_id` 长度 0、`active_connection_id_limit` 不发送、
  `max_datagram_frame_size=65536`、`version_information` 为
  `chosen=1 + [GREASE, 1]`（GREASE 每连接随机，和 Chrome 行为一致）。
  其中 `initial_max_streams_uni`、`active_connection_id_limit`、
  `max_datagram_frame_size`、`version_information` 由本地包
  `packages/l/lsquic_patched` 在编译前 patch `lsquic_enc_sess_ietf.c` /
  `lsquic_trans_params.c` 完成。
* **QUIC TLS ClientHello 已按 Edge 对齐**：`QuicClient` 复用
  `TlsFingerprint` 的 Chrome 画像，并通过本地 lsquic 包新增的
  `lsquic_set_ssl_configure_cb` 在 `SSL_set_connect_state` 前逐个 SSL 应用：
  key_share（`0x11ec + 0x1d`）、扩展随机排列、ECH GREASE、ALPS
  （extension 17613，payload `00 03 02 68 33`，即 h3 + 空 settings）、
  compress_certificate（brotli）。实测 ClientHello 的密码套件、分组
  `[4588, 29, 23, 24]`、ALPN、ALPS/ECH/compress_certificate 扩展以及
  `sigalgs`（含末尾 `0x0201`）均与 Edge 一致，扩展顺序按连接随机（与 Chrome
  相同）。
* **服务端单向流上限**：lsquic 客户端原本把 HTTP/3 服务端可发起的单向流硬编码为
  3 条。Cloudflare 在握手后会创建第 4 条单向流（priority/push 类），lsquic 误判
  `incoming stream 15 exceeds allowed max of 12` 并主动 CONNECTION_CLOSE。本地包
  把该上限改为与 TP 一致的 `es_init_max_streams_uni`（103），公网 Cloudflare H3
  因此恢复：3 个顺序请求均 `status=200`、`body≈1.3 MB`，
  `quic_created=1 / quic_reused=2`。
* **TLS 会话恢复（1-RTT）**：`enable_tls_session_cache` 打开时，首次连接的
  ticket 被缓存为 lsquic 的 resume info；后续新建连接会带上该信息。服务端接受时
  握手状态为 `RESUMED_OK`，拒绝/过期或握手未完成时自动丢弃 resume 并**无恢复
  重试一次**，不会让请求失败。只恢复 1-RTT；同时已打开 BoringSSL 的
  early data，若服务端 ticket 具备 0-RTT 能力，首个 H3 请求会在握手前进入
  0-RTT。本地 aioquic 实测服务端
  `HandshakeCompleted(session_resumed=True, early_data_accepted=True)`，
  0-RTT 请求正常返回 `status=200`；Cloudflare 的 ticket 实测 early-data
  reason 为 `unsupported_for_session`，因此公网未观察到 0-RTT 接受。
* **连接迁移/NAT rebinding**：`enable_quic_migration` 打开时使用 8 字节客户端
  SCID，并在当前请求全部完成后创建新的本地 UDP socket。本地包新增
  `LSQCP_LOCAL_ADDR` 参数，把新地址写回 lsquic 当前 path；服务端看到
  `PEER` 端口从 63353 变为 63354，同一 QUIC 连接上后续请求仍 `status=200`，
  `quic_created=1 quic_reused=2`。Cloudflare 公网同样通过（2 个请求均 200）。
* **MASQUE（进行中）**：`masque_test` 已能通过 lsquic 发送 HTTP/3 extended
  CONNECT（`:method=CONNECT`、`:protocol=connect-udp`、`capsule-protocol=?1`），
  本地 aioquic 服务端接受并返回 `200 OK`。HTTP Datagram 封装、UDP relay 和
  目标 QUIC 连接接入尚未完成。
* 当前限制：MASQUE 只完成 CONNECT 握手；连接迁移覆盖客户端本地端口/NAT
  rebinding，不包含服务端 preferred_address 或多路径；HTTP CONNECT 代理不
  支持 H3（SOCKS5 UDP 已支持）；公网 Google/Facebook H3 在当前网络仍超时。

验证：

```powershell
# 本地 aioquic HTTP/3 服务端（pip install aioquic）
python bench/network/aioquic_server.py 0
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/
# 顺序复用：3 个请求应只握手一次（服务端日志只有 1 个 HandshakeCompleted）
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-repeat=3
# 强制每个请求新建连接（用于对比/排障）
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-repeat=3 --h3-no-reuse
# 同一连接上的并发多路复用：warmup 后并发 4 个请求
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-concurrent=4
# 单请求超时取消，验证不会影响同连接上的其它请求
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-mixed
# SOCKS5 UDP 代理：另开一个本地 SOCKS5 UDP ASSOCIATE 代理
python bench/network/socks5_udp_proxy.py 0
build\windows\x64\release\fingerprint_test.exe --h3=https://127.0.0.1:<port>/ --h3-proxy=socks5://127.0.0.1:<proxy-port>
```

实测：本地 aioquic 3 个顺序请求 `status=200`、`body=2`，服务端仅 1 次
`HandshakeCompleted`、请求流为 0/4/8，`quic_created=1 / quic_reused=2`；
`--h3-concurrent=4` 得到 `ok=4/4 quic_created=1 quic_reused=4`；
`--h3-mixed` 得到 `slow_ok=0 slow_timeout=1 fast_ok=1 quic_created=1
quic_reused=2`（超时流被单独取消，fast 流正常完成）。Cloudflare 在早前网络
可用时 3 个请求均 `200 body≈1.3 MB`，耗时约 1.0s / 0.66s / 0.41s。

> 构建注意：上游 xmake 的 `lsquic` 包把 lsqpack 的 logger_ctx 传成 `conn` 指针，
> 而独立 `ls-qpack` 未启用 logger header，会把 `conn` 当 `FILE*` 调 `fprintf`，
> QUIC 握手时死锁。仓库内 `packages/l/lsquic_patched` 在编译前把 logger_ctx
> 置空，根 `xmake.lua` 通过 `add_repositories("local-repo .")` 注册；网络依赖
> 该包而不是官方 `lsquic`。同时 BoringSSL 固定 `lto=false`，与 lsquic 的依赖
> 使用同一份静态库，避免两套 BoringSSL 全局状态。
