#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "base/callback.h"
#include "base/config.h"
#include "network/tls_fingerprint.h"

struct uv_loop_s;
typedef struct uv_loop_s uv_loop_t;

namespace net {

// ===========================================================================
// TLS 连接参数
// ===========================================================================
struct TlsClientOptions {
  // 目标主机/端口（也是 TLS SNI 与证书校验名）。
  std::string host;
  uint16_t port{443};
  // 实际 TCP 连接地址（默认与 host/port 相同）；代理时指向代理服务器。
  std::string connect_host;
  uint16_t connect_port{0};

  // 隧道代理：SOCKS5 握手或 HTTP CONNECT，完成后再建立 TLS。
  enum class ProxyMode : uint8_t { kNone = 0, kSocks5, kHttpConnect };
  ProxyMode proxy_mode{ProxyMode::kNone};
  std::string proxy_username;
  std::string proxy_password;
  bool use_tls{true};  // false = 明文 TCP（http://）
  bool verify_peer{false};
  std::string ca_file;
  std::string ca_path;
  // 为空时使用 BoringSSL 默认 ClientHello。
  const TlsFingerprint* fingerprint{nullptr};
  // ALPS(h2) 应用设置负载，通常是 H2 SETTINGS 的序列化结果。
  std::string alps_settings;
  // 覆盖 ALPN（例如只允许 "http/1.1"）。
  std::vector<std::string> alpn_override;
  bool enable_keylog{false};
  std::string keylog_file;
  // TLS 会话缓存/resumption（默认开启）。
  bool enable_session_cache{true};
};

// ===========================================================================
// TlsClient —— libuv TCP + BoringSSL 传输层
// ===========================================================================
//
// 异步连接（DNS → TCP → TLS 握手），握手完成后通过 Write() 发送明文、
// 通过 ReadCallback 接收解密后的字节。所有回调都在构造时传入的 uv_loop
// 所在线程上触发。
//
// 生命周期：Close() 之后会且只会触发一次 CloseCallback；回调返回后对象
// 可能被销毁，回调里不要做"返回后还要用到 this"的操作。
// ===========================================================================
class BASE_EXPORT TlsClient {
 public:
  // status: 0 成功；非 0 为 -errno 或自定义错误码。
  using ConnectCallback =
      base::Callback<void(int status, const std::string& error)>;
  using ReadCallback = base::Callback<void(const char* data, size_t size)>;
  using CloseCallback = base::Callback<void(const std::string& error)>;

  explicit TlsClient(uv_loop_t* loop);
  ~TlsClient();

  TlsClient(const TlsClient&) = delete;
  TlsClient& operator=(const TlsClient&) = delete;

  // 开始连接。只能调用一次；失败通过 CloseCallback 上报。
  bool Connect(TlsClientOptions options,
               ConnectCallback on_connect,
               ReadCallback on_read,
               CloseCallback on_close);

  // 发送明文数据（TLS 模式下加密）。未连通或已关闭返回 false。
  bool Write(const void* data, size_t size);
  // 与 Write 相同，但接管缓冲区（明文 HTTP 路径可避免一次拷贝）。
  bool WriteOwned(std::string data);

  // 复用一条已建立的连接（连接池）：替换读/关闭回调，不触发连接回调。
  bool Attach(ReadCallback on_read, CloseCallback on_close);
  // 只替换关闭回调（连接池淘汰时使用），返回 false 表示关闭已结束。
  bool SetCloseCallback(CloseCallback on_close);
  // 摘除回调（放回连接池前调用），之后连接关闭不会再通知。
  void Detach();

  // 主动关闭；CloseCallback 在关闭完成后触发。
  void Close();

  [[nodiscard]] bool connected() const;
  [[nodiscard]] const std::string& alpn() const;
  [[nodiscard]] const std::string& tls_version() const;
  [[nodiscard]] const std::string& error() const;
  // 本次 TLS 握手是否复用了会话（resumption）。
  [[nodiscard]] bool tls_session_reused() const;
  // 各阶段耗时（毫秒）：DNS 解析 / TCP 连接 / TLS 握手。
  [[nodiscard]] double dns_time_ms() const;
  [[nodiscard]] double connect_time_ms() const;
  [[nodiscard]] double tls_time_ms() const;
  // 关闭流程是否已经走完（可以安全销毁对象）。
  [[nodiscard]] bool close_finished() const;
  // 实际发出的 ClientHello 字节（最多 32 KiB）。
  [[nodiscard]] const std::string& client_hello() const;
  [[nodiscard]] const ClientHelloInfo& client_hello_info() const;
  // 由 ClientHello 计算的 JA3 字符串（未完成握手时为空）。
  [[nodiscard]] std::string ja3() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
