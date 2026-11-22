#pragma once

#include <uv.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/callback.h"

namespace net {

struct TlsFingerprint;

// HTTP/3 客户端：lsquic 负责 QUIC 传输/TLS/QPACK/H3 帧，libuv 负责 UDP
// 收发与定时器。
//
// 一个 QuicClient 对象对应一条 QUIC 连接，可并发承载多个 H3 请求（每个请求
// 一个客户端发起流）；CancelRequest 只取消单个请求，不影响同连接上的其它流。
class QuicClient {
 public:
  using DataCallback = base::Callback<void(const char* data, size_t size)>;
  using DoneCallback =
      base::Callback<void(int error, const std::string& message)>;
  using ClosedCallback = base::Callback<void()>;
  using DatagramCallback = std::function<void(const char* data, size_t size)>;

  struct Options {
    std::string host;
    uint16_t port{443};
    std::string method{"GET"};
    std::string path{"/"};
    std::vector<std::pair<std::string, std::string>> headers;
    std::string body;
    std::string user_agent;
    // 与 HttpRequest 的 verify_ssl / CA 配置对应；QUIC 默认不校验证书。
    bool verify_peer{false};
    std::string ca_file;
    std::string ca_path;
    // 可选：把浏览器 TLS 画像应用到 QUIC 的 ClientHello。
    const TlsFingerprint* fingerprint{nullptr};
    // 可选：SOCKS5 UDP ASSOCIATE 代理。QUIC 的 UDP 数据报经代理中继。
    bool proxy_enabled{false};
    std::string proxy_host;
    uint16_t proxy_port{0};
    std::string proxy_username;
    std::string proxy_password;
    // 可选：缓存/尝试 QUIC TLS 会话恢复（需要服务端支持 ticket）。
    bool enable_session_resume{false};
    // 握手完成后切换本地 UDP 端口，验证 NAT rebinding/连接迁移。
    bool migrate_after_handshake{false};
    // MASQUE CONNECT-UDP 模式下接收 HTTP Datagram 的回调。
    DatagramCallback on_datagram;
  };

  explicit QuicClient(uv_loop_t* loop);
  ~QuicClient();

  QuicClient(const QuicClient&) = delete;
  QuicClient& operator=(const QuicClient&) = delete;

  // 建立连接并发起第一个请求。on_closed 在连接关闭时最多调用一次，
  // 用于让连接池移除失效条目。返回请求 id；0 表示失败。
  uint64_t Start(Options options,
                 DataCallback on_data,
                 DoneCallback on_done,
                 ClosedCallback on_closed = nullptr);

  // 在已有连接上发起新请求（握手未完成时先排队）。返回请求 id；0 表示失败。
  uint64_t StartRequest(Options options,
                        DataCallback on_data,
                        DoneCallback on_done);

  // 只取消一个请求流；连接和同连接上的其它请求继续工作。
  void CancelRequest(uint64_t request_id);

  // MASQUE：在已接受的 CONNECT-UDP 流上发送一条 HTTP Datagram payload。
  bool SendDatagram(const void* data, size_t size);

  [[nodiscard]] bool Ready() const;
  [[nodiscard]] bool Idle() const;
  [[nodiscard]] bool Matches(const Options& options) const;

  void Close();

 private:
  struct Impl;
  std::shared_ptr<Impl> impl_;
};

}  // namespace net
