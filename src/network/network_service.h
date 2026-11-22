#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/callback.h"
#include "base/config.h"
#include "network/h2_fingerprint.h"
#include "network/http.h"
#include "network/tls_fingerprint.h"

namespace net {

// ===========================================================================
// NetworkService —— libuv + BoringSSL HTTP/HTTPS 客户端
// ===========================================================================
//
// 内部持有 NetworkThread（独立 libuv 线程），所有 DNS / TCP / UDP / TLS /
// HTTP1.1 / HTTP2 / HTTP3 的 I/O 与协议处理都在该线程完成；回调也在该线程触发。
//
// 支持：
//   * http:// 与 https://（BoringSSL，ALPN 协商 h3 / h2 / http/1.1）
//   * 可自定义 TLS 指纹（JA3 维度）与 HTTP/2 指纹（Akamai 维度）
//   * 浏览器画像（chrome / chrome_120 / firefox / safari），自动生成默认头
//   * 重定向、超时、取消、gzip/deflate/zstd 解压
//
// 回调线程：调用方如果需要切回自己的线程（如 V8 isolate 线程），在回调里
// 自行 PostTask，不要直接操作其它线程的对象。
// ===========================================================================
class BASE_EXPORT NetworkService {
 public:
  using RequestId = uint64_t;
  using Task = base::Callback<void()>;

  struct Stats {
    uint64_t started{0};
    uint64_t succeeded{0};
    uint64_t failed{0};
    uint64_t timed_out{0};
    uint64_t aborted{0};
    // 连接复用统计。
    uint64_t h2_connections_created{0};
    uint64_t h2_connections_reused{0};
    uint64_t h1_connections_created{0};
    uint64_t h1_connections_reused{0};
    uint64_t quic_connections_created{0};
    uint64_t quic_connections_reused{0};
    // TLS 会话恢复统计（仅 https 请求）。
    uint64_t tls_handshakes{0};
    uint64_t tls_resumed{0};
  };

  NetworkService();
  ~NetworkService();

  NetworkService(const NetworkService&) = delete;
  NetworkService& operator=(const NetworkService&) = delete;

  // 启动/停止服务线程（幂等）。Stop() 会中止所有在途请求。
  bool Start();
  void Stop();
  [[nodiscard]] bool IsRunning() const;

  // 发起请求，返回请求 id；失败返回 0。
  // 回调（onloadstart/onprogress/onload/...）在服务线程触发。
  RequestId Send(HttpRequest request);

  // 取消请求（可在任意线程调用）。
  bool Cancel(RequestId id);

  // 在服务线程执行任务（可在任意线程调用）。
  void PostTask(Task task);

  // 是否复用连接（HTTP/1.1 keep-alive + HTTP/2 多路复用）。默认开启。
  // 关闭后每个请求都会重新建连，主要用于性能对比/调试。
  void SetReuseConnections(bool enabled);

  // 网络线程分片数（默认 1，范围 1..16）。需在 Start() 前设置。
  // 请求按 origin 哈希固定到一个分片，因此同一 origin 的连接复用/顺序不变；
  // 不同 origin 可以并行使用多个网络线程。
  void SetNetworkThreads(int count);
  [[nodiscard]] int network_threads() const;

  // 注册自定义浏览器画像（TLS + HTTP/2 指纹 + 默认头），之后可用
  // HttpRequest::browser_profile = name 选中它。内部持有指纹拷贝；
  // 与内置画像同名时覆盖内置画像。可重复注册（覆盖同名）。
  // headers 为空表示不发任何默认请求头（通常传
  // browser_profiles::Chrome().headers 之类再改 UA）。
  bool RegisterBrowserProfile(
      std::string name,
      const TlsFingerprint& tls,
      const H2Fingerprint& h2,
      std::string user_agent,
      std::vector<std::pair<std::string, std::string>> headers = {});

  // 当前服务线程是否就是调用线程。
  [[nodiscard]] bool IsOnServiceThread() const;

  [[nodiscard]] Stats GetStats() const;

  // 同步执行一个请求：阻塞调用线程直到完成（不要在本服务线程内调用）。
  // 返回的 HttpResponse 通过回调路径填充（成功/失败均返回）。
  HttpResponse Execute(HttpRequest request);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

// 进程级共享的 NetworkService（惰性启动、随进程存活）。
// 供 core/fetch、core/xml_http_request 等需要“共享连接池”的调用方使用；
// 与临时构造的 NetworkService 相比，它不会在每次请求后销毁线程/连接池。
BASE_EXPORT NetworkService& SharedNetworkService();

}  // namespace net
