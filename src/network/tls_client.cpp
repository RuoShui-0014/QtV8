#include "network/tls_client.h"

#include <uv.h>

#include "base/hash_map.h"

#if defined(_WIN32)
#include <winsock2.h>
#else
#include <arpa/inet.h>
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "network/proxy.h"
#include "network/tls_engine.h"

namespace net {
namespace {

using Clock = std::chrono::steady_clock;

double ElapsedMs(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start)
      .count();
}

// ---------------------------------------------------------------------------
// DNS 缓存（60s TTL）：同主机顺序请求时省掉重复的 getaddrinfo。
// ---------------------------------------------------------------------------
constexpr int kDnsCacheTtlSeconds = 60;

struct DnsEntry {
  sockaddr_storage address{};
  Clock::time_point expires_at{};
};

std::mutex g_dns_mutex;
base::NodeHashMap<std::string, DnsEntry>* DnsCache() {
  static auto* cache = new base::NodeHashMap<std::string, DnsEntry>();
  return cache;
}

bool LookupDnsCache(const std::string& host, sockaddr_storage* address) {
  std::lock_guard<std::mutex> lock(g_dns_mutex);
  auto* cache = DnsCache();
  auto it = cache->find(host);
  if (it == cache->end()) {
    return false;
  }
  if (Clock::now() > it->second.expires_at) {
    cache->erase(it);
    return false;
  }
  *address = it->second.address;
  return true;
}

void StoreDnsCache(const std::string& host, const sockaddr* address) {
  if (address == nullptr) {
    return;
  }
  const size_t length = address->sa_family == AF_INET6 ? sizeof(sockaddr_in6)
                                                       : sizeof(sockaddr_in);
  if (length > sizeof(sockaddr_storage)) {
    return;
  }
  DnsEntry entry;
  std::memcpy(&entry.address, address, length);
  entry.expires_at = Clock::now() + std::chrono::seconds(kDnsCacheTtlSeconds);
  std::lock_guard<std::mutex> lock(g_dns_mutex);
  auto* cache = DnsCache();
  if (cache->size() > 512) {
    cache->clear();
  }
  (*cache)[host] = entry;
}

// 每个 uv_write 请求拥有自己的数据副本。
struct WriteRequest {
  uv_write_t request{};
  std::string data;
  uv_buf_t buffer{};
};

}  // namespace

// ===========================================================================
// Impl
// ===========================================================================
struct TlsClient::Impl {
  uv_loop_t* loop{nullptr};
  uv_tcp_t tcp{};
  uv_connect_t connect_request{};
  uv_getaddrinfo_t resolver{};
  bool tcp_initialized{false};
  bool tcp_close_started{false};
  bool tcp_closed{false};
  bool resolver_pending{false};
  bool connect_pending{false};

  TlsClientOptions options;
  TlsEngine engine;

  std::string out;  // 等待写出的数据（TLS 模式为密文）
  // 读缓冲复用（libuv 同一时刻只有一个在途 read，可安全复用）。
  std::array<char, 64 * 1024> read_buffer{};
  // 写请求池：keep-alive 热路径上避免每次 uv_write 都 new/delete + 重新分配。
  std::vector<std::unique_ptr<WriteRequest>> write_pool;
  // 代理隧道握手状态（HTTP CONNECT / SOCKS5）。
  enum class ProxyStage : uint8_t {
    kNone = 0,
    kHttpConnect,
    kSocksGreeting,
    kSocksAuth,
    kSocksConnect,
  };
  ProxyStage proxy_stage{ProxyStage::kNone};
  std::string proxy_buffer;

  std::string error;
  bool closed{false};
  bool connected{false};
  bool close_notified{false};

  Clock::time_point started_at{};
  double dns_time_ms{0.0};
  double connect_time_ms{0.0};
  double tls_time_ms{0.0};

  ConnectCallback on_connect;
  ReadCallback on_read;
  CloseCallback on_close;

  const std::string& ConnectHost() const {
    return options.connect_host.empty() ? options.host : options.connect_host;
  }
  uint16_t ConnectPort() const {
    return options.connect_port != 0 ? options.connect_port : options.port;
  }
  bool ProxyActive() const { return proxy_stage != ProxyStage::kNone; }

  // -------------------------------------------------------------------------
  // 代理隧道（SOCKS5 / HTTP CONNECT）
  // -------------------------------------------------------------------------
  void WriteProxy(const std::string& data) {
    out.append(data);
    FlushSocket();
  }

  static std::string HostPort(const std::string& host, uint16_t port) {
    std::string result = host;
    if (result.find(':') != std::string::npos && result.front() != '[') {
      result = "[" + result + "]";
    }
    result += ':';
    result += std::to_string(port);
    return result;
  }

  void SendHttpConnect() {
    const std::string target = HostPort(options.host, options.port);
    std::string request;
    request.reserve(160);
    request += "CONNECT ";
    request += target;
    request += " HTTP/1.1\r\nHost: ";
    request += target;
    request += "\r\nProxy-Connection: keep-alive\r\n";
    if (!options.proxy_username.empty() || !options.proxy_password.empty()) {
      request += "Proxy-Authorization: ";
      request += BasicProxyAuthorization(options.proxy_username,
                                         options.proxy_password);
      request += "\r\n";
    }
    request += "\r\n";
    proxy_stage = ProxyStage::kHttpConnect;
    WriteProxy(request);
  }

  void SendSocksAuth() {
    if (options.proxy_username.size() > 255 ||
        options.proxy_password.size() > 255) {
      BeginClose("SOCKS5 用户名/密码过长");
      return;
    }
    std::string auth;
    auth.push_back(0x01);
    auth.push_back(static_cast<char>(options.proxy_username.size()));
    auth += options.proxy_username;
    auth.push_back(static_cast<char>(options.proxy_password.size()));
    auth += options.proxy_password;
    proxy_stage = ProxyStage::kSocksAuth;
    WriteProxy(auth);
  }

  void SendSocksConnect() {
    std::string request;
    request.push_back(0x05);
    request.push_back(0x01);  // CONNECT
    request.push_back(0x00);
    sockaddr_in address4{};
    sockaddr_in6 address6{};
    if (uv_ip4_addr(options.host.c_str(), options.port, &address4) == 0) {
      request.push_back(0x01);
      request.append(reinterpret_cast<const char*>(&address4.sin_addr), 4);
    } else if (uv_ip6_addr(options.host.c_str(), options.port, &address6) ==
               0) {
      request.push_back(0x04);
      request.append(reinterpret_cast<const char*>(&address6.sin6_addr), 16);
    } else {
      if (options.host.size() > 255) {
        BeginClose("SOCKS5 目标主机名过长");
        return;
      }
      request.push_back(0x03);
      request.push_back(static_cast<char>(options.host.size()));
      request += options.host;
    }
    request.push_back(static_cast<char>((options.port >> 8) & 0xff));
    request.push_back(static_cast<char>(options.port & 0xff));
    proxy_stage = ProxyStage::kSocksConnect;
    WriteProxy(request);
  }

  void StartTransport() {
    proxy_stage = ProxyStage::kNone;
    if (!options.use_tls) {
      connected = true;
      tls_time_ms = ElapsedMs(started_at) - dns_time_ms - connect_time_ms;
      NotifyConnected();
      return;
    }
    if (!InitTls()) {
      return;
    }
    // CONNECT 响应后可能还有代理提前发来的字节（TLS 记录）。
    if (!proxy_buffer.empty()) {
      engine.FeedCiphertext(proxy_buffer.data(), proxy_buffer.size());
      proxy_buffer.clear();
    }
    DriveHandshake();
  }

  void StartProxyOrTransport() {
    switch (options.proxy_mode) {
      case TlsClientOptions::ProxyMode::kSocks5: {
        std::string greeting;
        greeting.push_back(0x05);
        const bool has_auth =
            !options.proxy_username.empty() || !options.proxy_password.empty();
        greeting.push_back(has_auth ? 2 : 1);
        greeting.push_back(0x00);
        if (has_auth) {
          greeting.push_back(0x02);
        }
        proxy_stage = ProxyStage::kSocksGreeting;
        WriteProxy(greeting);
        return;
      }
      case TlsClientOptions::ProxyMode::kHttpConnect:
        SendHttpConnect();
        return;
      case TlsClientOptions::ProxyMode::kNone:
        StartTransport();
        return;
    }
  }

  void ProcessProxyData() {
    for (;;) {
      if (closed) {
        return;
      }
      if (proxy_stage == ProxyStage::kSocksGreeting) {
        if (proxy_buffer.size() < 2) {
          return;
        }
        const auto method = static_cast<uint8_t>(proxy_buffer[1]);
        proxy_buffer.erase(0, 2);
        if (method == 0x00) {
          SendSocksConnect();
          continue;
        }
        if (method == 0x02) {
          SendSocksAuth();
          continue;
        }
        BeginClose("SOCKS5 代理没有可接受的认证方式");
        return;
      }
      if (proxy_stage == ProxyStage::kSocksAuth) {
        if (proxy_buffer.size() < 2) {
          return;
        }
        const auto status = static_cast<uint8_t>(proxy_buffer[1]);
        proxy_buffer.erase(0, 2);
        if (status != 0x00) {
          BeginClose("SOCKS5 认证失败（用户名或密码错误）");
          return;
        }
        SendSocksConnect();
        continue;
      }
      if (proxy_stage == ProxyStage::kSocksConnect) {
        if (proxy_buffer.size() < 4) {
          return;
        }
        const auto address_type = static_cast<uint8_t>(proxy_buffer[3]);
        size_t address_length = 0;
        if (address_type == 0x01) {
          address_length = 4;
        } else if (address_type == 0x04) {
          address_length = 16;
        } else if (address_type == 0x03) {
          if (proxy_buffer.size() < 5) {
            return;
          }
          address_length = static_cast<uint8_t>(proxy_buffer[4]);
          address_length += 1;  // 长度字节
        } else {
          BeginClose("SOCKS5 响应地址类型非法");
          return;
        }
        const size_t total = 4 + address_length + 2;
        if (proxy_buffer.size() < total) {
          return;
        }
        const auto reply = static_cast<uint8_t>(proxy_buffer[1]);
        proxy_buffer.erase(0, total);
        if (reply != 0x00) {
          static const char* kErrors[] = {
              "成功",       "一般错误",     "规则不允许",
              "网络不可达", "主机不可达",   "连接被拒绝",
              "TTL 过期",   "不支持的命令", "不支持的地址类型"};
          const std::string reason =
              reply < sizeof(kErrors) / sizeof(kErrors[0]) ? kErrors[reply]
                                                           : "未知错误";
          BeginClose("SOCKS5 连接目标失败: " + reason);
          return;
        }
        StartTransport();
        return;
      }
      if (proxy_stage == ProxyStage::kHttpConnect) {
        const size_t header_end = proxy_buffer.find("\r\n\r\n");
        if (header_end == std::string::npos) {
          if (proxy_buffer.size() > 64 * 1024) {
            BeginClose("代理 CONNECT 响应头过大");
          }
          return;
        }
        const std::string head = proxy_buffer.substr(0, header_end);
        proxy_buffer.erase(0, header_end + 4);
        int status = 0;
        const size_t http = head.find("HTTP/");
        if (http != std::string::npos) {
          const size_t space = head.find(' ', http);
          if (space != std::string::npos) {
            status = std::atoi(head.c_str() + space + 1);
          }
        }
        if (status < 200 || status >= 300) {
          BeginClose("代理 CONNECT 失败: HTTP " + std::to_string(status));
          return;
        }
        StartTransport();
        return;
      }
      return;
    }
  }

  // -------------------------------------------------------------------------
  // libuv 回调
  // -------------------------------------------------------------------------
  static void OnAlloc(uv_handle_t* handle,
                      size_t suggested_size,
                      uv_buf_t* buffer) {
    auto* impl = static_cast<Impl*>(handle->data);
    buffer->base = impl->read_buffer.data();
    buffer->len = std::min(suggested_size, impl->read_buffer.size());
  }

  static void OnRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buf) {
    auto* impl = static_cast<Impl*>(stream->data);
    if (nread <= 0) {
      if (nread < 0) {
        if (nread == UV_EOF) {
          impl->BeginClose("连接已被对端关闭");
        } else {
          impl->BeginClose(uv_strerror(static_cast<int>(nread)));
        }
      }
      return;
    }

    if (impl->ProxyActive()) {
      impl->proxy_buffer.append(buf->base, static_cast<size_t>(nread));
      impl->ProcessProxyData();
      return;
    }

    if (!impl->options.use_tls) {
      if (impl->on_read) {
        impl->on_read(buf->base, static_cast<size_t>(nread));
      }
      return;
    }

    impl->engine.FeedCiphertext(buf->base, static_cast<size_t>(nread));
    if (impl->closed) {
      return;
    }
    if (!impl->engine.handshake_done()) {
      impl->DriveHandshake();
    } else {
      impl->PumpReads();
    }
  }

  static void OnWrite(uv_write_t* request, int status) {
    auto* write_request = static_cast<WriteRequest*>(request->data);
    auto* impl = static_cast<Impl*>(write_request->request.handle->data);
    if (impl != nullptr && impl->write_pool.size() < 16) {
      write_request->data.clear();
      impl->write_pool.emplace_back(write_request);
    } else {
      delete write_request;
    }
    if (status < 0 && impl != nullptr && !impl->closed) {
      impl->BeginClose(uv_strerror(status));
    }
  }

  static void OnResolved(uv_getaddrinfo_t* request,
                         int status,
                         struct addrinfo* result) {
    auto* impl = static_cast<Impl*>(request->data);
    impl->resolver_pending = false;
    if (status < 0 || result == nullptr) {
      if (result != nullptr) {
        uv_freeaddrinfo(result);
      }
      if (impl->closed) {
        impl->MaybeFinalize();
        return;
      }
      impl->BeginClose(std::string("DNS 解析失败: ") + uv_strerror(status));
      impl->MaybeFinalize();
      return;
    }
    struct addrinfo* first = result;
    if (impl->closed) {
      uv_freeaddrinfo(result);
      impl->MaybeFinalize();
      return;
    }
    impl->dns_time_ms = ElapsedMs(impl->started_at);
    StoreDnsCache(impl->ConnectHost(), first->ai_addr);
    const bool started = impl->StartConnect(first->ai_addr);
    uv_freeaddrinfo(result);
    if (!started) {
      impl->MaybeFinalize();
    }
  }

  static void OnConnected(uv_connect_t* request, int status) {
    auto* impl = static_cast<Impl*>(request->data);
    impl->connect_pending = false;
    if (impl->closed) {
      impl->MaybeFinalize();
      return;
    }
    if (status < 0) {
      impl->BeginClose(std::string("TCP 连接失败: ") + uv_strerror(status));
      impl->MaybeFinalize();
      return;
    }

    uv_tcp_nodelay(&impl->tcp, 1);
    // 放大收发缓冲，利于大响应/高并发（UDP 无关，仅 TCP）。
    int buffer_size = 1 << 20;
    uv_recv_buffer_size(reinterpret_cast<uv_handle_t*>(&impl->tcp),
                        &buffer_size);
    uv_send_buffer_size(reinterpret_cast<uv_handle_t*>(&impl->tcp),
                        &buffer_size);
    uv_read_start(reinterpret_cast<uv_stream_t*>(&impl->tcp), OnAlloc, OnRead);
    // connect_time 只算 TCP 连接（不含 DNS）。
    impl->connect_time_ms = ElapsedMs(impl->started_at) - impl->dns_time_ms;

    if (impl->options.proxy_mode != TlsClientOptions::ProxyMode::kNone) {
      impl->StartProxyOrTransport();
      return;
    }
    impl->StartTransport();
  }

  static void OnTcpClosed(uv_handle_t* handle) {
    auto* impl = static_cast<Impl*>(handle->data);
    impl->tcp_closed = true;
    impl->MaybeFinalize();
  }

  // -------------------------------------------------------------------------
  // 连接流程
  // -------------------------------------------------------------------------
  bool StartConnect(const struct sockaddr* address) {
    if (closed || address == nullptr) {
      return false;
    }
    connect_request.data = this;
    connect_pending = true;
    const int result =
        uv_tcp_connect(&connect_request, &tcp, address, OnConnected);
    if (result != 0) {
      connect_pending = false;
      BeginClose(std::string("TCP 连接发起失败: ") + uv_strerror(result));
      return false;
    }
    return true;
  }

  bool InitTls() {
    TlsEngineOptions engine_options;
    engine_options.host = options.host;
    engine_options.verify_peer = options.verify_peer;
    engine_options.ca_file = options.ca_file;
    engine_options.ca_path = options.ca_path;
    engine_options.fingerprint = options.fingerprint;
    engine_options.alps_settings = options.alps_settings;
    engine_options.alpn_override = options.alpn_override;
    engine_options.enable_keylog = options.enable_keylog;
    engine_options.keylog_file = options.keylog_file;
    engine_options.enable_session_cache = options.enable_session_cache;
    std::string init_error;
    if (!engine.Init(engine_options, &init_error)) {
      BeginClose(init_error.empty() ? "TLS 初始化失败" : init_error);
      return false;
    }
    return true;
  }

  void DriveHandshake() {
    if (closed) {
      return;
    }
    std::string handshake_error;
    const TlsEngine::Status status = engine.Handshake(&handshake_error);
    FlushEngine();
    if (closed) {
      return;
    }
    if (status == TlsEngine::Status::kOk) {
      connected = true;
      tls_time_ms = ElapsedMs(started_at) - dns_time_ms - connect_time_ms;
      NotifyConnected();
      if (closed) {
        return;
      }
      PumpReads();
      return;
    }
    if (status == TlsEngine::Status::kWantRead ||
        status == TlsEngine::Status::kWantWrite) {
      return;
    }
    BeginClose(handshake_error.empty() ? "TLS 握手失败" : handshake_error);
  }

  void PumpReads() {
    if (closed || !engine.handshake_done()) {
      return;
    }
    char buffer[16384];
    for (;;) {
      if (closed) {
        return;
      }
      size_t bytes_read = 0;
      std::string read_error;
      const TlsEngine::Status status =
          engine.Read(buffer, sizeof(buffer), &bytes_read, &read_error);
      if (status == TlsEngine::Status::kOk) {
        if (bytes_read > 0 && on_read) {
          on_read(buffer, bytes_read);
        }
        continue;
      }
      if (status == TlsEngine::Status::kWantWrite) {
        FlushEngine();
        continue;
      }
      if (status == TlsEngine::Status::kWantRead) {
        return;
      }
      if (status == TlsEngine::Status::kClosed) {
        BeginClose("对端关闭了 TLS 连接");
        return;
      }
      BeginClose(read_error.empty() ? "TLS 读取失败" : read_error);
      return;
    }
  }

  void NotifyConnected() {
    auto callback = std::move(on_connect);
    on_connect = nullptr;
    if (callback) {
      callback(0, std::string());
    }
  }

  // -------------------------------------------------------------------------
  // 写出
  // -------------------------------------------------------------------------
  void FlushEngine() {
    engine.DrainOutput(&out);
    if (!out.empty()) {
      FlushSocket();
    }
  }

  void FlushSocket() {
    if (closed || out.empty() || !tcp_initialized || tcp_close_started) {
      return;
    }
    if (connect_pending) {
      // 还没连上：数据留在 out 里，连接成功后统一写出。
      return;
    }
    std::unique_ptr<WriteRequest> holder;
    if (!write_pool.empty()) {
      holder = std::move(write_pool.back());
      write_pool.pop_back();
    } else {
      holder = std::make_unique<WriteRequest>();
    }
    // swap：请求对象保留旧缓冲，out 继续复用上一次的容量。
    holder->data.swap(out);
    out.clear();
    holder->buffer = uv_buf_init(
        holder->data.data(), static_cast<unsigned int>(holder->data.size()));
    holder->request.data = holder.get();
    WriteRequest* write_request = holder.release();
    const int result =
        uv_write(&write_request->request, reinterpret_cast<uv_stream_t*>(&tcp),
                 &write_request->buffer, 1, OnWrite);
    if (result != 0) {
      // 失败路径不用池，直接释放。
      delete write_request;
      BeginClose(std::string("发送数据失败: ") + uv_strerror(result));
    }
  }

  bool WritePlain(const void* data, size_t size) {
    out.append(static_cast<const char*>(data), size);
    FlushSocket();
    return !closed;
  }

  bool WriteOwned(std::string data) {
    if (closed || !connected || data.empty()) {
      return false;
    }
    if (options.use_tls) {
      return WriteTls(data.data(), data.size());
    }
    if (out.empty()) {
      out.swap(data);  // 零拷贝：调用方构造好的报文直接交给 uv_write
    } else {
      out.append(data);
    }
    FlushSocket();
    return !closed;
  }

  bool WriteTls(const void* data, size_t size) {
    std::string write_error;
    if (!engine.Write(static_cast<const char*>(data), size, &write_error)) {
      BeginClose(write_error.empty() ? "TLS 写入失败" : write_error);
      return false;
    }
    FlushEngine();
    return !closed;
  }

  // -------------------------------------------------------------------------
  // 关闭
  // -------------------------------------------------------------------------
  void BeginClose(std::string message) {
    if (closed) {
      return;
    }
    closed = true;
    if (error.empty() && !message.empty()) {
      error = std::move(message);
    }
    if (tcp_initialized && !tcp_close_started) {
      uv_read_stop(reinterpret_cast<uv_stream_t*>(&tcp));
    }
    if (resolver_pending) {
      // 取消 DNS 请求；无论成功与否 OnResolved 都会被调用，用于收尾。
      uv_cancel(reinterpret_cast<uv_req_t*>(&resolver));
    }
    if (tcp_initialized && !tcp_close_started) {
      tcp_close_started = true;
      uv_close(reinterpret_cast<uv_handle_t*>(&tcp), OnTcpClosed);
    }
    MaybeFinalize();
  }

  void MaybeFinalize() {
    if (close_notified) {
      return;
    }
    if (resolver_pending) {
      return;
    }
    if (tcp_initialized && !tcp_closed) {
      return;
    }
    close_notified = true;
    auto callback = std::move(on_close);
    on_close = nullptr;
    on_read = nullptr;
    on_connect = nullptr;
    if (callback) {
      callback(error);
    }
  }
};

// ===========================================================================
// TlsClient
// ===========================================================================
TlsClient::TlsClient(uv_loop_t* loop) : impl_(std::make_unique<Impl>()) {
  impl_->loop = loop;
}

TlsClient::~TlsClient() {
  // 约定：调用方在 CloseCallback 之后、且没有在途回调时销毁对象。
  impl_->on_connect = nullptr;
  impl_->on_read = nullptr;
  impl_->on_close = nullptr;
  if (impl_->resolver_pending) {
    uv_cancel(reinterpret_cast<uv_req_t*>(&impl_->resolver));
    impl_->resolver_pending = false;
  }
  if (impl_->tcp_initialized && !impl_->tcp_close_started) {
    impl_->tcp_close_started = true;
    if (impl_->tcp.data != nullptr) {
      impl_->tcp.data = nullptr;  // OnWrite 里据此判断对象是否还在
    }
    uv_close(reinterpret_cast<uv_handle_t*>(&impl_->tcp), nullptr);
  }
}

bool TlsClient::Connect(TlsClientOptions options,
                        ConnectCallback on_connect,
                        ReadCallback on_read,
                        CloseCallback on_close) {
  impl_->options = std::move(options);
  impl_->on_connect = std::move(on_connect);
  impl_->on_read = std::move(on_read);
  impl_->on_close = std::move(on_close);

  if (impl_->loop == nullptr || impl_->options.host.empty() ||
      impl_->ConnectHost().empty() || impl_->ConnectPort() == 0) {
    impl_->BeginClose("连接参数不合法");
    return false;
  }
  impl_->started_at = Clock::now();
  impl_->dns_time_ms = 0.0;
  impl_->connect_time_ms = 0.0;
  impl_->tls_time_ms = 0.0;
  if (uv_tcp_init(impl_->loop, &impl_->tcp) != 0) {
    impl_->BeginClose("初始化 TCP 句柄失败");
    return false;
  }
  impl_->tcp_initialized = true;
  impl_->tcp.data = impl_.get();

  const std::string& host = impl_->ConnectHost();
  const uint16_t port = impl_->ConnectPort();

  sockaddr_in address4{};
  if (uv_ip4_addr(host.c_str(), port, &address4) == 0) {
    return impl_->StartConnect(reinterpret_cast<const sockaddr*>(&address4));
  }
  sockaddr_in6 address6{};
  if (uv_ip6_addr(host.c_str(), port, &address6) == 0) {
    return impl_->StartConnect(reinterpret_cast<const sockaddr*>(&address6));
  }

  // 命中 DNS 缓存时直接连接。
  sockaddr_storage cached{};
  if (LookupDnsCache(host, &cached)) {
    sockaddr_in cached_address{};
    std::memcpy(&cached_address, &cached, sizeof(sockaddr_in));
    if (cached_address.sin_family == AF_INET) {
      cached_address.sin_port = htons(port);
      return impl_->StartConnect(
          reinterpret_cast<const sockaddr*>(&cached_address));
    }
    sockaddr_in6 cached_address6{};
    std::memcpy(&cached_address6, &cached, sizeof(sockaddr_in6));
    if (cached_address6.sin6_family == AF_INET6) {
      cached_address6.sin6_port = htons(port);
      return impl_->StartConnect(
          reinterpret_cast<const sockaddr*>(&cached_address6));
    }
  }

  addrinfo hints{};
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;
  impl_->resolver.data = impl_.get();
  impl_->resolver_pending = true;
  const std::string port_text = std::to_string(port);
  const int result =
      uv_getaddrinfo(impl_->loop, &impl_->resolver, Impl::OnResolved,
                     host.c_str(), port_text.c_str(), &hints);
  if (result != 0) {
    impl_->resolver_pending = false;
    impl_->BeginClose(std::string("DNS 请求失败: ") + uv_strerror(result));
    return false;
  }
  return true;
}

bool TlsClient::WriteOwned(std::string data) {
  return impl_->WriteOwned(std::move(data));
}

bool TlsClient::Write(const void* data, size_t size) {
  if (impl_->closed || !impl_->connected || size == 0) {
    return false;
  }
  if (!impl_->options.use_tls) {
    return impl_->WritePlain(data, size);
  }
  return impl_->WriteTls(data, size);
}

bool TlsClient::Attach(ReadCallback on_read, CloseCallback on_close) {
  if (impl_->closed || !impl_->connected || impl_->tcp_close_started) {
    return false;
  }
  impl_->on_connect = nullptr;
  impl_->on_read = std::move(on_read);
  impl_->on_close = std::move(on_close);
  return true;
}

bool TlsClient::SetCloseCallback(CloseCallback on_close) {
  if (impl_->close_notified) {
    return false;
  }
  impl_->on_connect = nullptr;
  impl_->on_read = nullptr;
  impl_->on_close = std::move(on_close);
  return true;
}

void TlsClient::Detach() {
  impl_->on_connect = nullptr;
  impl_->on_read = nullptr;
  impl_->on_close = nullptr;
}

void TlsClient::Close() {
  impl_->BeginClose(std::string());
}

bool TlsClient::connected() const {
  return impl_->connected && !impl_->closed;
}

const std::string& TlsClient::alpn() const {
  return impl_->engine.alpn();
}

const std::string& TlsClient::tls_version() const {
  return impl_->engine.tls_version();
}

bool TlsClient::tls_session_reused() const {
  return impl_->engine.session_reused();
}

const std::string& TlsClient::error() const {
  return impl_->error;
}

double TlsClient::dns_time_ms() const {
  return impl_->dns_time_ms;
}

double TlsClient::connect_time_ms() const {
  return impl_->connect_time_ms;
}

double TlsClient::tls_time_ms() const {
  return impl_->tls_time_ms;
}

bool TlsClient::close_finished() const {
  return impl_->close_notified;
}

const std::string& TlsClient::client_hello() const {
  return impl_->engine.client_hello();
}

const ClientHelloInfo& TlsClient::client_hello_info() const {
  return impl_->engine.client_hello_info();
}

std::string TlsClient::ja3() const {
  return impl_->engine.ja3();
}

}  // namespace net
