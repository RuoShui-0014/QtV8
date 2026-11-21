# src/network —— 网络层

本目录的 HTTP 栈只有 `NetworkService`（libcurl 实现已移除），另有 WebSocket：

| 组件 | 底层 | 用途 |
|------|------|------|
| `NetworkService`（`network_service.*`） | **libuv + BoringSSL** | HTTP/1.1 + HTTP/2，浏览器指纹模拟、连接复用 |
| `WebSocketServer` / `WebSocketClient` | libwebsockets + libuv | DevTools / 通用 WebSocket |

Linux 上 `src/cro_network` 的 cronet 兼容层也直接使用 `NetworkService`。
本文件只讲 `NetworkService`。

## 1. 能力

* `http://` / `https://`，TLS 由 BoringSSL 完成，ALPN 协商 `h2` / `http/1.1`
* HTTP/1.1：chunked、content-length、close-delimited、1xx 中间响应、trailer
* HTTP/2（**nghttp2**）：多路复用、SETTINGS/WINDOW_UPDATE、HPACK、流量控制、
  PING/GOAWAY/RST_STREAM 全部由 nghttp2 处理；本模块只配置指纹相关的连接前言与
  请求头顺序
* **连接复用**：HTTP/1.1 keep-alive 池 + HTTP/2 共享连接（Chrome 行为），
  同源请求不再重复 TCP/TLS 握手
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

> JA4_c 的确定方式：`sha256(排序后扩展(去掉 SNI/ALPN) + "_" + 按线上顺序的 sigalgs)`
> 取前 12 位；用 Chrome 150 的公开 JA4 `…_806a8c22fdea` 反推出 Chrome 150+
> 的 sigalgs = ML-DSA 三件套 + 上述 8 个，而 131–149 就是这 8 个，所以本客户端
> 的 Chrome 画像（目标 131）能完整命中。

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

## 3. 性能（本机 Windows，Release 语义的 debug 构建）

```powershell
build\windows\x64\debug\test_network_client.exe --bench --bench-live --bench-requests=500
# release 构建（数字更接近真实吞吐）
xmake f -y -m release --node_sdk= --v8_dir="E:/src/v8_13.0.245.18/v8" -o build_release
xmake build -y test_network_client
build_release\windows\x64\release\test_network_client.exe --bench --bench-requests=2000
```

本机 Windows 实测（`--bench --bench-requests=2000`）：

| 场景 | debug 构建 | release 构建 |
|------|-----------|--------------|
| 本地 HTTP/1.1 顺序（连接复用） | **~16k req/s**（p50 0.06 ms） | **~26k req/s**（p50 0.04 ms） |
| 本地 HTTP/1.1 32 线程并发 | **~23.5k req/s** | **~48k req/s** |
| 本地 HTTP/1.1 异步在途 64 | **~25k req/s** | **~50k req/s** |
| 本地 64 KiB 响应 | **~740 MB/s** | **~980 MB/s** |
| 线程往返（空任务，衡量 Execute 固定开销） | **~0.8 µs/次** | **~2.4–3.6 µs/次** |

真实网络（Cloudflare，debug 构建）：

| 场景 | 结果 |
|------|------|
| 每请求独立连接 | 501 ms/请求（TCP 165 + TLS 168 + RTT） |
| 连接复用（HTTP/2） | **176 ms/请求**（≈1 RTT，10 次请求只握手 1 次） |

### 3.1 固定开销是怎么降下来的

`Execute` 的空任务往返从 ~8–10 µs 降到 **~2.4–3.6 µs（release）/ ~0.8 µs（debug，服务线程热循环）**：

1. **分片任务队列**（16 个 shard）：每个生产者线程固定一个 shard，避免 32 线程抢同一把队列锁；
2. **合并唤醒**：`wake_pending` 原子标志保证同一时刻最多一个 `uv_async_send`，
   循环线程一次 `Drain` 批量处理所有 shard；
3. **去掉条件变量**：`Execute` 等待改用 `WaitOnAddress`（Windows）/ futex（Linux）+
   短暂自旋（5 µs）后阻塞，并用 `WakeByAddress*` 唤醒；
4. **缓存连接池 key**：`PoolKey` 只在每次 attempt 计算一次；过期连接清理限频到 500 ms，
   不再每请求扫描整个连接池；
5. **写路径零拷贝**：明文 HTTP/1.1 的请求报文直接 `swap` 进 `uv_write` 缓冲；
   TLS 路径把 `BIO_read` 直接读进输出缓冲（去掉 stack buffer→append 的第二次拷贝），
   `DrainOutput` 在目标为空时直接交换缓冲区；
6. **读缓冲 / 写请求对象池**：读缓冲每连接复用，`WriteRequest` 池化，热路径无 malloc/free。

> 空任务往返在 release 下约 2.4–3.6 µs，主要下限是「生产者唤醒服务线程」+「服务线程
> 唤醒调用线程」两次 OS 调度；继续压低需要让服务线程常驻自旋，但那样会阻塞 libuv
> 读事件、拉高真实请求延迟，因此没有采用。

### 3.2 解析器 microbenchmark（与端到端分开）

解析器性能单独测，不混进网络基准：

```powershell
build\windows\x64\debug\test_network_http1.exe --bench
```

实测（llhttp，4.3 KB 响应：197 B 头 + 4 KiB body，5 万次循环）：

| 方式 | 结果 |
|------|------|
| 整块喂入 | **~2.0 µs/req（~2.1 GB/s）** |
| 逐字节喂入 | **~69 µs/req（16.2 ns/byte）** |

说明：

* 与早期实现相比（顺序 11.3k、并发 9.5k、64 KiB 575 MB/s），主要优化：
  1. 每源空闲连接上限 8 → 32（32 线程并发不再反复建连）；
  2. 响应头/响应体零拷贝：`HttpHeaders` 改为有序 vector（去掉每个头部一次
     multimap 节点分配），头部直接 move 给 `HttpResponse`，无解压/无
     `onprogress` 时 llhttp 把 body 直接写进 `response.body`；
  3. 复用读缓冲（去掉每次 read 的 64 KiB malloc/free）与写请求池
     （keep-alive 热路径不再 new/delete `WriteRequest`）；
  4. 大小写不敏感比较不再分配临时小写字符串；请求报文按长度 reserve；
  5. 成功路径同步从请求表移除上下文，省掉每请求一次 uv_async 唤醒；
  6. 放大 socket 收发缓冲（1 MiB）。
* `NetworkService::SetReuseConnections(false)` 可关闭连接复用，用于对比/调试。
* 连接池参数：HTTP/1.1 每源最多 32 条空闲连接、空闲 60 s 淘汰；HTTP/2 每源一条
  连接，多路复用所有并发流。

## 3.3 代理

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

## 9. 已知限制

* HTTP/2 每个来源最多一条连接（多路复用）；没有实现 0-RTT、服务端推送
  （nghttp2 会拒绝 PUSH_PROMISE）、QUIC/HTTP3。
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
