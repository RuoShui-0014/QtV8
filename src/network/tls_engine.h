#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "network/tls_fingerprint.h"

namespace net {

// ===========================================================================
// TLS 引擎配置（与 socket 无关）
// ===========================================================================
struct TlsEngineOptions {
  // SNI 与证书校验使用的主机名。
  std::string host;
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
  // 客户端 TLS 会话缓存（TLS 1.2 session id / TLS 1.3 ticket）：新连接命中
  // 会话时走 resumption，省去完整握手。默认开启。
  bool enable_session_cache{true};
};

// ===========================================================================
// TlsEngine —— BoringSSL 握手与加解密（不持有 socket）
// ===========================================================================
//
// 使用内存 BIO：调用方把网络收到的密文交给 FeedCiphertext()，把
// DrainOutput() 取到的密文写回网络；明文通过 Read()/Write() 收发。
// 这样 TLS 指纹可以脱离网络单独测试。
// ===========================================================================
class TlsEngine {
 public:
  enum class Status {
    kOk = 0,
    kWantRead,
    kWantWrite,
    kClosed,
    kError,
  };

  TlsEngine();
  ~TlsEngine();

  TlsEngine(const TlsEngine&) = delete;
  TlsEngine& operator=(const TlsEngine&) = delete;

  bool Init(const TlsEngineOptions& options, std::string* error);

  // 推进握手。返回 kOk 表示握手完成。
  Status Handshake(std::string* error);

  // 读取明文。返回 kOk 时 bytes_read > 0。
  Status Read(char* buffer,
              size_t capacity,
              size_t* bytes_read,
              std::string* error);

  // 写入明文（BoringSSL 内部会切成 TLS 记录）。
  bool Write(const char* data, size_t size, std::string* error);

  // 喂入网络收到的密文。
  void FeedCiphertext(const char* data, size_t size);

  // 取出待发送的密文。
  void DrainOutput(std::string* out);

  [[nodiscard]] bool handshake_done() const;
  [[nodiscard]] const std::string& alpn() const;
  // 本次握手是否复用了缓存会话（TLS 1.2 session id / TLS 1.3 PSK）。
  [[nodiscard]] bool session_reused() const;
  [[nodiscard]] const std::string& tls_version() const;
  // 实际发出的 ClientHello 字节（最多 32 KiB）。
  [[nodiscard]] const std::string& client_hello() const;
  [[nodiscard]] const ClientHelloInfo& client_hello_info() const;
  [[nodiscard]] std::string ja3() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
