#include "network/quic_client.h"

#include "lsquic.h"
#include "lsxpack_header.h"
#include "network/tls_fingerprint.h"

#include <brotli/decode.h>
#include <openssl/ssl.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <string_view>
#include <unordered_map>
#include <vector>

extern "C" void lsquic_set_ssl_configure_cb(
    void (*cb)(SSL*, void*));

namespace net {
namespace {

constexpr size_t kMaxCachedSessions = 64;
std::mutex g_session_mutex;
std::unordered_map<std::string, std::string> g_sessions;

std::string SessionKey(const QuicClient::Options& options) {
  return options.host + ":" + std::to_string(options.port) +
         (options.verify_peer ? "|verify|" : "|noverify|") + options.ca_file +
         "|" + options.ca_path;
}

void PutVarint(std::string* out, uint64_t value) {
  if (value < (1u << 6)) {
    out->push_back(static_cast<char>(value));
  } else if (value < (1u << 14)) {
    out->push_back(static_cast<char>(0x40 | (value >> 8)));
    out->push_back(static_cast<char>(value & 0xFF));
  } else if (value < (1u << 30)) {
    out->push_back(static_cast<char>(0x80 | (value >> 24)));
    out->push_back(static_cast<char>((value >> 16) & 0xFF));
    out->push_back(static_cast<char>((value >> 8) & 0xFF));
    out->push_back(static_cast<char>(value & 0xFF));
  } else {
    out->push_back(static_cast<char>(0xC0 | ((value >> 56) & 0x3F)));
    for (int shift = 48; shift >= 0; shift -= 8) {
      out->push_back(static_cast<char>((value >> shift) & 0xFF));
    }
  }
}

bool ReadVarint(const unsigned char** cursor,
                const unsigned char* end,
                uint64_t* value) {
  if (*cursor >= end) {
    return false;
  }
  const unsigned char first = **cursor;
  const size_t length = static_cast<size_t>(1) << (first >> 6);
  if (static_cast<size_t>(end - *cursor) < length) {
    return false;
  }
  uint64_t result = first & 0x3F;
  for (size_t i = 1; i < length; ++i) {
    result = (result << 8) | (*cursor)[i];
  }
  *cursor += length;
  *value = result;
  return true;
}

int BrotliDecompress(SSL* /*ssl*/,
                     CRYPTO_BUFFER** out,
                     size_t uncompressed_len,
                     const uint8_t* in,
                     size_t in_len) {
  uint8_t* data = nullptr;
  CRYPTO_BUFFER* buffer = CRYPTO_BUFFER_alloc(&data, uncompressed_len);
  if (buffer == nullptr) {
    return 0;
  }
  size_t decoded = uncompressed_len;
  if (BrotliDecoderDecompress(in_len, in, &decoded, data) !=
          BROTLI_DECODER_RESULT_SUCCESS ||
      decoded != uncompressed_len) {
    CRYPTO_BUFFER_free(buffer);
    return 0;
  }
  *out = buffer;
  return 1;
}

// QUIC 版的 Chrome TLS 画像：与 TCP 版共用密码套件/sigalgs，但 ALPN、扩展和
// 组列表按 Edge 实测的 QUIC ClientHello 调整。
TlsFingerprint MakeQuicFingerprint(const TlsFingerprint& in) {
  TlsFingerprint fp = in;
  fp.alpn = {"h3"};
  fp.ocsp_stapling = false;
  fp.signed_certificate_timestamp = false;
  fp.renegotiate_explicit = false;
  fp.trust_anchors = false;
  fp.alps = in.alps;
  fp.ech_grease = in.ech_grease;
  fp.permute_extensions = in.permute_extensions;
  fp.cert_compression_algorithms.clear();
  for (uint16_t algorithm : in.cert_compression_algorithms) {
    if (algorithm == 2) {  // 目前只注册了 brotli 解压
      fp.cert_compression_algorithms.push_back(algorithm);
      break;
    }
  }
  if (in.name.rfind("chrome", 0) == 0) {
    // Edge/Chrome QUIC 实测：无 GREASE、groups 只到 P-256，key_share 为
    // X25519MLKEM768 + X25519。
    fp.grease = false;
    fp.supported_groups = {0x11ec, 0x001d, 0x0017, 0x0018};
    fp.key_share_groups = {0x11ec, 0x001d};
  } else {
    fp.supported_groups = in.supported_groups;
    fp.key_share_groups = in.key_share_groups;
  }
  return fp;
}

constexpr size_t kMaxUdpPayload = 64 * 1024;
constexpr int kHandshakeTimeoutMs = 10000;
constexpr size_t kMaxActiveRequests = 256;
constexpr size_t kMaxWaitingRequests = 1024;
constexpr char kDefaultUserAgent[] =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) "
    "AppleWebKit/537.36 (KHTML, like Gecko) "
    "Chrome/131.0.0.0 Safari/537.36";

void DeleteUdp(uv_handle_t* handle) {
  delete reinterpret_cast<uv_udp_t*>(handle);
}

void DeleteTimer(uv_handle_t* handle) {
  delete reinterpret_cast<uv_timer_t*>(handle);
}

}  // namespace

struct QuicClient::Impl : std::enable_shared_from_this<Impl> {
  struct RequestState {
    Impl* owner{nullptr};
    uint64_t id{0};
    Options options;
    DataCallback on_data;
    DoneCallback on_done;
    bool headers_sent{false};
    bool done{false};
    bool stream_requested{false};
    lsquic_stream_t* stream{nullptr};

    struct HeaderSpan {
      size_t name_offset{0};
      size_t name_length{0};
      size_t value_offset{0};
      size_t value_length{0};
    };
    std::string header_buf;
    std::vector<HeaderSpan> header_spans;
    std::vector<lsxpack_header> header_array;
  };

  explicit Impl(uv_loop_t* loop_in) : loop(loop_in) {}

  uv_loop_t* loop{nullptr};
  uv_udp_t* udp{nullptr};
  uv_timer_t* timer{nullptr};
  SSL_CTX* ssl_ctx{nullptr};
  SSL* ssl_handle{nullptr};
  bool early_data_accepted{false};
  std::string early_data_reason;
  lsquic_engine_t* engine{nullptr};
  lsquic_conn_t* conn{nullptr};

  sockaddr_storage local_addr{};
  sockaddr_storage peer_addr{};
  socklen_t local_addr_len{0};
  socklen_t peer_addr_len{0};

  uv_tcp_t* control{nullptr};
  sockaddr_storage proxy_addr{};
  socklen_t proxy_addr_len{0};
  sockaddr_storage relay_addr{};
  socklen_t relay_addr_len{0};
  std::string proxy_read;
  char proxy_alloc[4096]{};
  int proxy_state{0};  // 0=greeting, 1=auth, 2=associate
  bool resolving_proxy{false};

  Options conn_options;
  std::string default_user_agent;
  std::vector<char> read_buffer;

  std::deque<std::unique_ptr<RequestState>> waiting;
  std::unordered_map<RequestState*, std::unique_ptr<RequestState>> active;
  std::unordered_map<uint64_t, RequestState*> by_id;
  std::vector<std::unique_ptr<RequestState>> free_states;
  uint64_t next_request_id{1};
  std::deque<std::string> out_datagrams;
  lsquic_stream_t* masque_stream{nullptr};

  struct ResolveCtx {
    std::shared_ptr<Impl> self;
    uv_getaddrinfo_t request{};
    bool proxy{false};
  };
  uv_getaddrinfo_t* resolver{nullptr};
  bool resolving{false};

  struct ProxyWrite {
    uv_write_t request{};
    std::string data;
  };

  bool handshake_done{false};
  bool handshake_resumed{false};
  bool migrated{false};
  bool closing{false};
  bool conn_closed{false};
  bool closed_notified{false};
  int udp_send_error{0};
  std::string resume_info;
  bool resume_attempted{false};


  ClosedCallback on_closed;

  lsquic_engine_settings settings{};
  lsquic_engine_api api{};

  struct UdpSend {
    uv_udp_send_t request{};
    std::string data;
    sockaddr_storage destination{};
  };

  ~Impl() { Close(); }

  static Impl* Self(void* ctx) { return static_cast<Impl*>(ctx); }

  // ---- lsquic 回调 ------------------------------------------------------
  static int OnPacketsOut(void* ctx,
                          const struct lsquic_out_spec* specs,
                          unsigned count) {
    Impl* self = Self(ctx);
    if (self == nullptr || self->closing || self->udp == nullptr) {
      return 0;
    }
    int sent = 0;
    for (unsigned i = 0; i < count; ++i) {
      const lsquic_out_spec& spec = specs[i];
      std::string data;
      for (size_t j = 0; j < spec.iovlen; ++j) {
        data.append(static_cast<const char*>(spec.iov[j].iov_base),
                    spec.iov[j].iov_len);
      }
      const int result =
          self->SendOutgoing(std::move(data), spec.dest_sa);
      if (result != 0) {
        if (self->udp_send_error == 0) {
          self->udp_send_error = result;
        }
        continue;
      }
      ++sent;
    }
    return sent;
  }

  int UdpSendNow(std::string&& data, const sockaddr* destination) {
    if (udp == nullptr) {
      return UV_EBADF;
    }
    auto* send = new UdpSend();
    send->data = std::move(data);
    if (destination->sa_family == AF_INET6) {
      std::memcpy(&send->destination, destination, sizeof(sockaddr_in6));
    } else {
      std::memcpy(&send->destination, destination, sizeof(sockaddr_in));
    }
    uv_buf_t buffer{};
    buffer.base = send->data.data();
    buffer.len = static_cast<decltype(buffer.len)>(send->data.size());
    send->request.data = send;
    const int result = uv_udp_send(
        &send->request, udp, &buffer, 1,
        reinterpret_cast<const sockaddr*>(&send->destination),
        [](uv_udp_send_t* request, int) {
          delete static_cast<UdpSend*>(request->data);
        });
    if (result != 0) {
      delete send;
    }
    return result;
  }

  int SendOutgoing(std::string&& data, const sockaddr* destination) {
    if (!conn_options.proxy_enabled) {
      return UdpSendNow(std::move(data), destination);
    }
    if (relay_addr_len == 0) {
      return UV_ENOTCONN;
    }
    std::string packet;
    packet.reserve(data.size() + 22);
    packet.push_back(0);  // RSV
    packet.push_back(0);
    packet.push_back(0);  // FRAG
    if (destination->sa_family == AF_INET) {
      const auto* addr = reinterpret_cast<const sockaddr_in*>(destination);
      packet.push_back(1);  // ATYP IPv4
      const auto* bytes = reinterpret_cast<const uint8_t*>(&addr->sin_addr);
      packet.append(reinterpret_cast<const char*>(bytes), 4);
      const uint16_t port = ntohs(addr->sin_port);
      packet.push_back(static_cast<char>((port >> 8) & 0xFF));
      packet.push_back(static_cast<char>(port & 0xFF));
    } else if (destination->sa_family == AF_INET6) {
      const auto* addr = reinterpret_cast<const sockaddr_in6*>(destination);
      packet.push_back(4);  // ATYP IPv6
      packet.append(reinterpret_cast<const char*>(&addr->sin6_addr), 16);
      const uint16_t port = ntohs(addr->sin6_port);
      packet.push_back(static_cast<char>((port >> 8) & 0xFF));
      packet.push_back(static_cast<char>(port & 0xFF));
    } else {
      return UV_EINVAL;
    }
    packet += data;
    return UdpSendNow(std::move(packet),
                      reinterpret_cast<const sockaddr*>(&relay_addr));
  }

  static void OnTimer(uv_timer_t* handle) {
    Impl* self = static_cast<Impl*>(handle->data);
    if (self != nullptr) {
      self->Process();
    }
  }

  static void OnAlloc(uv_handle_t* handle,
                      size_t /*suggested*/,
                      uv_buf_t* buffer) {
    Impl* self = static_cast<Impl*>(handle->data);
    buffer->base = self->read_buffer.data();
    buffer->len = static_cast<decltype(buffer->len)>(self->read_buffer.size());
  }

  static void OnRecv(uv_udp_t* handle,
                     ssize_t nread,
                     const uv_buf_t* /*buffer*/,
                     const struct sockaddr* address,
                     unsigned /*flags*/) {
    Impl* self = static_cast<Impl*>(handle->data);
    if (self == nullptr) {
      return;
    }
    if (nread > 0) {
      if (self->conn_options.proxy_enabled) {
        size_t offset = 0;
        if (!ParseSocks5Udp(self->read_buffer.data(),
                            static_cast<size_t>(nread), &offset)) {
          return;
        }
        const size_t payload_size = static_cast<size_t>(nread) - offset;
        std::memmove(self->read_buffer.data(),
                     self->read_buffer.data() + offset, payload_size);
        self->OnRecvPacket(static_cast<ssize_t>(payload_size),
                           reinterpret_cast<const sockaddr*>(&self->peer_addr));
        return;
      }
      const sockaddr* from =
          address != nullptr
              ? address
              : reinterpret_cast<const sockaddr*>(&self->peer_addr);
      self->OnRecvPacket(nread, from);
    } else if (nread < 0 && nread != UV_ECANCELED) {
      self->FailConnection(
          static_cast<int>(-nread),
          std::string("QUIC UDP 接收失败: ") +
              uv_strerror(static_cast<int>(-nread)));
    }
  }

  static bool ParseSocks5Udp(const char* data, size_t size, size_t* offset) {
    if (size < 4 || data[0] != 0 || data[1] != 0 || data[2] != 0) {
      return false;
    }
    size_t position = 4;
    switch (data[3]) {
      case 1:
        position += 4 + 2;
        break;
      case 4:
        position += 16 + 2;
        break;
      case 3:
        if (size < 5) {
          return false;
        }
        position += 1 + static_cast<uint8_t>(data[4]) + 2;
        break;
      default:
        return false;
    }
    if (position > size) {
      return false;
    }
    *offset = position;
    return true;
  }

  // ---- 生命周期 --------------------------------------------------------
  uint64_t Start(Options options_in,
                 DataCallback data_cb,
                 DoneCallback done_cb,
                 ClosedCallback closed_cb) {
    if (closing || conn != nullptr || engine != nullptr) {
      return 0;
    }
    conn_options = options_in;
    default_user_agent = options_in.user_agent.empty()
                             ? std::string(kDefaultUserAgent)
                             : options_in.user_agent;
    on_closed = std::move(closed_cb);

    if (!InitConnection()) {
      return 0;
    }
    return AddRequest(std::move(options_in), std::move(data_cb),
                      std::move(done_cb));
  }

  uint64_t StartRequest(Options options_in,
                        DataCallback data_cb,
                        DoneCallback done_cb) {
    if (closing || conn_closed) {
      return 0;
    }
    if (!resolving && conn == nullptr && engine == nullptr) {
      return 0;
    }
    if (!Matches(options_in)) {
      return 0;
    }
    const uint64_t id = AddRequest(std::move(options_in), std::move(data_cb),
                                   std::move(done_cb));
    if (id != 0 && conn != nullptr) {
      // StartRequest 由 network task 调用，不在 lsquic 回调栈内；这里主动
      // 驱动一次 engine，确保新 stream 的 on_write 被派发。
      Process();
      Process();
    }
    return id;
  }

  std::unique_ptr<RequestState> AcquireState() {
    if (!free_states.empty()) {
      std::unique_ptr<RequestState> state = std::move(free_states.back());
      free_states.pop_back();
      return state;
    }
    return std::make_unique<RequestState>();
  }

  void ReleaseState(std::unique_ptr<RequestState> state) {
    if (state == nullptr || closing) {
      return;
    }
    state->owner = nullptr;
    state->id = 0;
    state->options = Options{};
    state->on_data = DataCallback{};
    state->on_done = DoneCallback{};
    state->headers_sent = false;
    state->done = false;
    state->stream_requested = false;
    state->stream = nullptr;
    state->header_buf.clear();
    state->header_spans.clear();
    state->header_array.clear();
    if (free_states.size() < 256) {
      free_states.push_back(std::move(state));
    }
  }

  uint64_t AddRequest(Options options_in,
                      DataCallback data_cb,
                      DoneCallback done_cb) {
    if (active.size() >= kMaxActiveRequests ||
        waiting.size() >= kMaxWaitingRequests) {
      return 0;
    }
    auto state = AcquireState();
    state->owner = this;
    state->id = next_request_id++;
    state->options = std::move(options_in);
    state->on_data = std::move(data_cb);
    state->on_done = std::move(done_cb);
    const uint64_t id = state->id;
    RequestState* raw = state.get();
    by_id[id] = raw;
    waiting.push_back(std::move(state));
    Pump();
    return id;
  }

  bool ResolveHost(const std::string& host, uint16_t port, bool proxy) {
    sockaddr_in address{};
    if (uv_ip4_addr(host.c_str(), port, &address) == 0) {
      if (proxy) {
        return StartProxyConnect(
            reinterpret_cast<const sockaddr*>(&address), sizeof(address));
      }
      return StartConnect(reinterpret_cast<const sockaddr*>(&address),
                          sizeof(address));
    }
    auto ctx = std::make_unique<ResolveCtx>();
    ctx->self = shared_from_this();
    ctx->request.data = ctx.get();
    ctx->proxy = proxy;
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = proxy ? SOCK_STREAM : SOCK_DGRAM;
    const std::string port_text = std::to_string(port);
    const int result = uv_getaddrinfo(loop, &ctx->request, &Impl::OnResolved,
                                      host.c_str(), port_text.c_str(), &hints);
    if (result != 0) {
      return false;
    }
    resolver = &ctx->request;
    resolving = true;
    resolving_proxy = proxy;
    ctx.release();
    return true;
  }

  bool InitConnection() {
    read_buffer.resize(kMaxUdpPayload);
    if (conn_options.proxy_enabled) {
      return ResolveHost(conn_options.proxy_host, conn_options.proxy_port,
                         /*proxy=*/true);
    }
    return ResolveHost(conn_options.host, conn_options.port, /*proxy=*/false);
  }

  static void OnResolved(uv_getaddrinfo_t* request,
                         int status,
                         addrinfo* result) {
    auto* ctx = static_cast<ResolveCtx*>(request->data);
    auto self = std::move(ctx->self);
    const bool proxy = ctx->proxy;
    delete ctx;
    if (self == nullptr) {
      if (result != nullptr) {
        uv_freeaddrinfo(result);
      }
      return;
    }
    self->resolver = nullptr;
    self->resolving = false;
    self->resolving_proxy = false;
    if (self->closing) {
      if (result != nullptr) {
        uv_freeaddrinfo(result);
      }
      return;
    }
    if (status < 0 || result == nullptr) {
      self->FailConnection(status < 0 ? status : 1,
                           std::string(proxy ? "QUIC 代理 DNS 解析失败: "
                                             : "QUIC DNS 解析失败: ") +
                               uv_strerror(status < 0 ? status : 1));
      return;
    }
    const addrinfo* selected = result;
    while (selected != nullptr && selected->ai_family != AF_INET) {
      selected = selected->ai_next;
    }
    bool started = false;
    if (selected != nullptr) {
      started = proxy
                    ? self->StartProxyConnect(
                          selected->ai_addr,
                          static_cast<socklen_t>(selected->ai_addrlen))
                    : self->StartConnect(
                          selected->ai_addr,
                          static_cast<socklen_t>(selected->ai_addrlen));
    }
    uv_freeaddrinfo(result);
    if (!started) {
      self->FailConnection(1, proxy ? "QUIC 代理连接失败" : "QUIC 初始化失败");
    }
  }

  bool StartProxyConnect(const sockaddr* proxy, socklen_t proxy_len) {
    if (closing) {
      return false;
    }
    proxy_addr_len = proxy_len;
    std::memset(&proxy_addr, 0, sizeof(proxy_addr));
    std::memcpy(&proxy_addr, proxy, proxy_len);

    control = new uv_tcp_t();
    uv_tcp_init(loop, control);
    control->data = this;
    auto* request = new uv_connect_t();
    request->data = this;
    const int result = uv_tcp_connect(
        request, control, reinterpret_cast<const sockaddr*>(&proxy_addr),
        OnProxyConnected);
    if (result != 0) {
      delete request;
      uv_close(reinterpret_cast<uv_handle_t*>(control),
               [](uv_handle_t* handle) {
                 delete reinterpret_cast<uv_tcp_t*>(handle);
               });
      control = nullptr;
      return false;
    }
    return true;
  }

  static void OnProxyConnected(uv_connect_t* request, int status) {
    Impl* self = static_cast<Impl*>(request->data);
    delete request;
    if (self == nullptr) {
      return;
    }
    if (status < 0) {
      self->FailConnection(status,
                           std::string("SOCKS5 代理连接失败: ") +
                               uv_strerror(status));
      return;
    }
    if (uv_read_start(reinterpret_cast<uv_stream_t*>(self->control),
                      OnProxyAlloc, OnProxyRead) != 0) {
      self->FailConnection(1, "SOCKS5 代理读取启动失败");
      return;
    }
    std::string greeting;
    if (self->conn_options.proxy_username.empty()) {
      greeting.assign("\x05\x01\x00", 3);
    } else {
      greeting.assign("\x05\x02\x00\x02", 4);
    }
    if (!self->SendProxy(greeting)) {
      self->FailConnection(1, "SOCKS5 握手发送失败");
    }
  }

  static void OnProxyAlloc(uv_handle_t* handle,
                           size_t /*suggested*/,
                           uv_buf_t* buffer) {
    auto* self = static_cast<Impl*>(handle->data);
    buffer->base = self->proxy_alloc;
    buffer->len = sizeof(self->proxy_alloc);
  }

  static void OnProxyRead(uv_stream_t* stream,
                          ssize_t nread,
                          const uv_buf_t* buffer) {
    auto* self = static_cast<Impl*>(stream->data);
    if (self == nullptr) {
      return;
    }
    if (nread < 0) {
      self->FailConnection(
          static_cast<int>(-nread),
          std::string("SOCKS5 代理连接关闭: ") +
              uv_strerror(static_cast<int>(nread)));
      return;
    }
    if (nread == 0) {
      return;
    }
    self->proxy_read.append(buffer->base, static_cast<size_t>(nread));
    self->ProcessProxyReply();
  }

  bool SendProxy(const std::string& data) {
    if (control == nullptr) {
      return false;
    }
    auto* write = new ProxyWrite();
    write->data = data;
    write->request.data = write;
    uv_buf_t buffer{};
    buffer.base = write->data.data();
    buffer.len = static_cast<decltype(buffer.len)>(write->data.size());
    const int result = uv_write(
        &write->request, reinterpret_cast<uv_stream_t*>(control), &buffer, 1,
        [](uv_write_t* request, int) {
          delete static_cast<ProxyWrite*>(request->data);
        });
    if (result != 0) {
      delete write;
      return false;
    }
    return true;
  }

  void ProcessProxyReply() {
    if (proxy_state == 0) {
      if (proxy_read.size() < 2) {
        return;
      }
      const uint8_t method = static_cast<uint8_t>(proxy_read[1]);
      proxy_read.erase(0, 2);
      if (method == 0x00) {
        proxy_state = 2;
        SendAssociate();
      } else if (method == 0x02 && !conn_options.proxy_username.empty()) {
        proxy_state = 1;
        SendProxyAuth();
      } else {
        FailConnection(1, "SOCKS5 代理不接受认证方式");
      }
      return;
    }
    if (proxy_state == 1) {
      if (proxy_read.size() < 2) {
        return;
      }
      const uint8_t status = static_cast<uint8_t>(proxy_read[1]);
      proxy_read.erase(0, 2);
      if (status != 0) {
        FailConnection(1, "SOCKS5 用户名密码认证失败");
        return;
      }
      proxy_state = 2;
      SendAssociate();
      return;
    }
    if (proxy_state != 2) {
      return;
    }
    if (proxy_read.size() < 4) {
      return;
    }
    const uint8_t reply = static_cast<uint8_t>(proxy_read[1]);
    const uint8_t atyp = static_cast<uint8_t>(proxy_read[3]);
    size_t total = 0;
    size_t addr_offset = 4;
    if (atyp == 1) {
      total = 4 + 4 + 2;
    } else if (atyp == 4) {
      total = 4 + 16 + 2;
    } else if (atyp == 3) {
      if (proxy_read.size() < 5) {
        return;
      }
      total = 5 + static_cast<uint8_t>(proxy_read[4]) + 2;
    } else {
      FailConnection(1, "SOCKS5 UDP 应答地址类型无效");
      return;
    }
    if (proxy_read.size() < total) {
      return;
    }
    if (reply != 0) {
      FailConnection(1, "SOCKS5 UDP ASSOCIATE 失败");
      return;
    }
    sockaddr_in relay{};
    relay.sin_family = AF_INET;
    if (atyp == 1) {
      std::memcpy(&relay.sin_addr, proxy_read.data() + addr_offset, 4);
      addr_offset += 4;
    } else if (atyp == 4) {
      // 代理返回 IPv6 时仍使用代理本身的 IPv4 地址作为中继目标。
      if (proxy_addr.ss_family == AF_INET) {
        relay.sin_addr =
            reinterpret_cast<const sockaddr_in*>(&proxy_addr)->sin_addr;
      }
      addr_offset += 16;
    } else {
      if (proxy_addr.ss_family == AF_INET) {
        relay.sin_addr =
            reinterpret_cast<const sockaddr_in*>(&proxy_addr)->sin_addr;
      }
      addr_offset += 1 + static_cast<uint8_t>(proxy_read[4]);
    }
    if (relay.sin_addr.s_addr == 0 && proxy_addr.ss_family == AF_INET) {
      relay.sin_addr =
          reinterpret_cast<const sockaddr_in*>(&proxy_addr)->sin_addr;
    }
    const auto* port_bytes =
        reinterpret_cast<const uint8_t*>(proxy_read.data() + addr_offset);
    relay.sin_port = htons(static_cast<uint16_t>(
        (static_cast<uint16_t>(port_bytes[0]) << 8) | port_bytes[1]));
    std::memcpy(&relay_addr, &relay, sizeof(relay));
    relay_addr_len = sizeof(relay);
    proxy_read.erase(0, total);
    proxy_state = 3;
    if (!ResolveHost(conn_options.host, conn_options.port, /*proxy=*/false)) {
      FailConnection(1, "SOCKS5 代理后解析目标失败");
    }
  }

  void SendProxyAuth() {
    std::string auth;
    auth.push_back(1);
    auth.push_back(static_cast<char>(conn_options.proxy_username.size()));
    auth += conn_options.proxy_username;
    auth.push_back(static_cast<char>(conn_options.proxy_password.size()));
    auth += conn_options.proxy_password;
    if (!SendProxy(auth)) {
      FailConnection(1, "SOCKS5 认证发送失败");
    }
  }

  void SendAssociate() {
    const std::string request("\x05\x03\x00\x01\x00\x00\x00\x00\x00\x00", 10);
    if (!SendProxy(request)) {
      FailConnection(1, "SOCKS5 UDP ASSOCIATE 发送失败");
    }
  }

  bool StartConnect(const sockaddr* peer, socklen_t peer_len) {
    if (closing) {
      return false;
    }
    peer_addr_len = peer_len;
    std::memset(&peer_addr, 0, sizeof(peer_addr));
    std::memcpy(&peer_addr, peer, peer_len);

    udp = new uv_udp_t();
    uv_udp_init(loop, udp);
    udp->data = this;
    sockaddr_in bind_address{};
    uv_ip4_addr("0.0.0.0", 0, &bind_address);
    if (uv_udp_bind(udp, reinterpret_cast<const sockaddr*>(&bind_address),
                    0) != 0) {
      return false;
    }
    local_addr_len = sizeof(local_addr);
    int local_len = static_cast<int>(sizeof(local_addr));
    uv_udp_getsockname(udp, reinterpret_cast<sockaddr*>(&local_addr),
                       &local_len);
    local_addr_len = static_cast<socklen_t>(local_len);
    if (uv_udp_recv_start(udp, OnAlloc, OnRecv) != 0) {
      return false;
    }

    timer = new uv_timer_t();
    uv_timer_init(loop, timer);
    timer->data = this;

    ssl_ctx = SSL_CTX_new(TLS_method());
    if (ssl_ctx == nullptr) {
      return false;
    }
    SSL_CTX_set_min_proto_version(ssl_ctx, TLS1_3_VERSION);
    SSL_CTX_set_max_proto_version(ssl_ctx, TLS1_3_VERSION);
    if (conn_options.verify_peer) {
      SSL_CTX_set_verify(ssl_ctx, SSL_VERIFY_PEER, nullptr);
      if (!conn_options.ca_file.empty() || !conn_options.ca_path.empty()) {
        const char* ca_file =
            conn_options.ca_file.empty() ? nullptr : conn_options.ca_file.c_str();
        const char* ca_path =
            conn_options.ca_path.empty() ? nullptr : conn_options.ca_path.c_str();
        if (SSL_CTX_load_verify_locations(ssl_ctx, ca_file, ca_path) != 1) {
          return false;
        }
      } else {
        SSL_CTX_set_default_verify_paths(ssl_ctx);
      }
    } else {
      SSL_CTX_set_verify(ssl_ctx, SSL_VERIFY_NONE, nullptr);
    }
    if (conn_options.enable_session_resume) {
      SSL_CTX_set_session_cache_mode(ssl_ctx, SSL_SESS_CACHE_CLIENT);
      SSL_CTX_sess_set_new_cb(ssl_ctx, &Impl::OnNewSession);
      // lsquic 只在自建 SSL_CTX 的分支里开启 early data；我们通过
      // ea_get_ssl_ctx 提供 ctx 时必须自己打开，否则 ticket 永远不具 0-RTT 能力。
      SSL_CTX_set_early_data_enabled(ssl_ctx, 1);
    }
    if (conn_options.fingerprint != nullptr) {
      const TlsFingerprint fingerprint =
          MakeQuicFingerprint(*conn_options.fingerprint);
      std::string error;
      if (!ApplyTlsFingerprintContext(ssl_ctx, fingerprint, &error)) {
        return false;
      }
      SSL_CTX_set_min_proto_version(ssl_ctx, TLS1_3_VERSION);
      SSL_CTX_set_max_proto_version(ssl_ctx, TLS1_3_VERSION);
      SSL_CTX_set_permute_extensions(ssl_ctx, 1);
      for (uint16_t algorithm : fingerprint.cert_compression_algorithms) {
        if (algorithm == 2) {
          SSL_CTX_add_cert_compression_alg(ssl_ctx, 2, nullptr,
                                           BrotliDecompress);
        }
      }
    }

    static std::once_flag ssl_configure_once;
    std::call_once(ssl_configure_once,
                   [] { lsquic_set_ssl_configure_cb(&Impl::OnSslNew); });

    static std::once_flag global_once;
    std::call_once(global_once, [] {
      lsquic_global_init(LSQUIC_GLOBAL_CLIENT);
      lsquic_set_log_level("error");
    });

    lsquic_engine_init_settings(&settings, LSENG_HTTP);
    settings.es_versions = 1u << LSQVER_I001;
    settings.es_ua = default_user_agent.c_str();
    settings.es_handshake_to = kHandshakeTimeoutMs * 1000;
    settings.es_idle_timeout = 30;
    settings.es_max_header_list_size = 256 * 1024;
    // 对齐 Edge/Chrome 实测的 QUIC transport parameters（见 README §12）。
    settings.es_max_udp_payload_size_rx = 1472;
    settings.es_init_max_stream_data_bidi_remote = 6 * 1024 * 1024;
    settings.es_init_max_stream_data_uni = 6 * 1024 * 1024;
    settings.es_init_max_streams_uni = 103;
    settings.es_scid_len = conn_options.migrate_after_handshake ? 8 : 0;
    settings.es_datagrams = 1;

    api = lsquic_engine_api{};
    api.ea_settings = &settings;
    static const lsquic_stream_if stream_if = {
        &Impl::OnNewConn,     // on_new_conn
        nullptr,              // on_goaway_received
        &Impl::OnConnClosed,  // on_conn_closed
        &Impl::OnNewStream,   // on_new_stream
        &Impl::OnRead,        // on_read
        &Impl::OnWrite,       // on_write
        &Impl::OnClose,       // on_close
        &Impl::OnDgWrite,     // on_dg_write
        &Impl::OnDatagram,    // on_datagram
        &Impl::OnHskDone,     // on_hsk_done
    };
    api.ea_stream_if = &stream_if;
    api.ea_stream_if_ctx = this;
    api.ea_packets_out = &Impl::OnPacketsOut;
    api.ea_packets_out_ctx = this;
    api.ea_get_ssl_ctx = &Impl::GetSslCtx;
    engine = lsquic_engine_new(LSENG_HTTP, &api);
    if (engine == nullptr) {
      return false;
    }

    if (conn_options.enable_session_resume) {
      resume_info = LoadSession(conn_options);
      resume_attempted = !resume_info.empty();
    }
    return ConnectOnEngine(/*process=*/true);
  }

  bool ConnectOnEngine(bool process) {
    if (engine == nullptr || conn != nullptr || closing) {
      return false;
    }
    const unsigned char* resume_data = nullptr;
    size_t resume_size = 0;
    if (resume_attempted && !resume_info.empty()) {
      resume_data =
          reinterpret_cast<const unsigned char*>(resume_info.data());
      resume_size = resume_info.size();
    }
    conn = lsquic_engine_connect(
        engine, LSQVER_I001,
        reinterpret_cast<const sockaddr*>(&local_addr),
        reinterpret_cast<const sockaddr*>(&peer_addr), this, nullptr,
        conn_options.host.c_str(), 0, resume_data, resume_size, nullptr, 0);
    if (conn == nullptr) {
      return false;
    }
    if (process) {
      Process();
    }
    return true;
  }

  static SSL_CTX* GetSslCtx(void* peer_ctx, const struct sockaddr*) {
    return Self(peer_ctx)->ssl_ctx;
  }

  void ApplySslFingerprint(SSL* ssl) {
    ssl_handle = ssl;
    if (conn_options.fingerprint == nullptr) {
      return;
    }
    const TlsFingerprint fingerprint =
        MakeQuicFingerprint(*conn_options.fingerprint);
    ApplyTlsFingerprintConnection(ssl, fingerprint, "", nullptr);
    if (fingerprint.alps) {
      // Edge 的 QUIC ALPS 是 ALPN h3 + 空 settings（扩展 17613）。
      SSL_set_alps_use_new_codepoint(ssl, 1);
      SSL_add_application_settings(
          ssl, reinterpret_cast<const uint8_t*>("h3"), 2,
          reinterpret_cast<const uint8_t*>(""), 0);
    }
  }

  static void OnSslNew(SSL* ssl, void* peer_ctx) {
    auto* self = static_cast<Impl*>(peer_ctx);
    if (self != nullptr) {
      self->ApplySslFingerprint(ssl);
    }
  }

  static void StoreSession(const Options& options,
                           const unsigned char* data,
                           size_t size) {
    if (data == nullptr || size == 0) {
      return;
    }
    const std::string key = SessionKey(options);
    std::lock_guard<std::mutex> lock(g_session_mutex);
    if (g_sessions.size() >= kMaxCachedSessions &&
        g_sessions.find(key) == g_sessions.end()) {
      g_sessions.erase(g_sessions.begin());
    }
    g_sessions[key] =
        std::string(reinterpret_cast<const char*>(data), size);
  }

  static std::string LoadSession(const Options& options) {
    std::lock_guard<std::mutex> lock(g_session_mutex);
    auto it = g_sessions.find(SessionKey(options));
    return it == g_sessions.end() ? std::string() : it->second;
  }

  static int OnNewSession(SSL* ssl, SSL_SESSION* session) {
    lsquic_conn_t* conn = lsquic_ssl_to_conn(ssl);
    if (conn == nullptr) {
      return 0;
    }
    Impl* self = reinterpret_cast<Impl*>(lsquic_conn_get_ctx(conn));
    if (self == nullptr || !self->conn_options.enable_session_resume) {
      return 0;
    }
    unsigned char* info = nullptr;
    size_t info_len = 0;
    if (lsquic_ssl_sess_to_resume_info(ssl, session, &info, &info_len) == 0 &&
        info != nullptr) {
      StoreSession(self->conn_options, info, info_len);
    }
    std::free(info);
    return 0;
  }

  void MaybeMigrate() {
    if (migrated || !conn_options.migrate_after_handshake || closing) {
      return;
    }
    migrated = true;
    auto* replacement = new uv_udp_t();
    uv_udp_init(loop, replacement);
    replacement->data = this;
    sockaddr_in bind_address{};
    uv_ip4_addr("0.0.0.0", 0, &bind_address);
    if (uv_udp_bind(replacement,
                    reinterpret_cast<const sockaddr*>(&bind_address), 0) != 0) {
      uv_close(reinterpret_cast<uv_handle_t*>(replacement), DeleteUdp);
      return;
    }
    sockaddr_storage new_local{};
    int new_len = static_cast<int>(sizeof(new_local));
    if (uv_udp_getsockname(replacement,
                           reinterpret_cast<sockaddr*>(&new_local),
                           &new_len) != 0 ||
        uv_udp_recv_start(replacement, OnAlloc, OnRecv) != 0) {
      uv_close(reinterpret_cast<uv_handle_t*>(replacement), DeleteUdp);
      return;
    }
    lsquic_conn_set_param(
        conn, LSQCP_LOCAL_ADDR,
        reinterpret_cast<const sockaddr*>(&new_local),
        static_cast<size_t>(new_len));
    uv_udp_t* previous = udp;
    udp = replacement;
    std::memcpy(&local_addr, &new_local, sizeof(new_local));
    local_addr_len = static_cast<socklen_t>(new_len);
    if (previous != nullptr) {
      uv_udp_recv_stop(previous);
      uv_close(reinterpret_cast<uv_handle_t*>(previous), DeleteUdp);
    }
  }

  bool SendDatagram(const void* data, size_t size) {
    if (closing || conn == nullptr || masque_stream == nullptr || size == 0) {
      return false;
    }
    std::string packet;
    const uint64_t stream_id =
        static_cast<uint64_t>(lsquic_stream_id(masque_stream));
    PutVarint(&packet, stream_id / 4);
    PutVarint(&packet, 0);  // Context ID
    packet.append(static_cast<const char*>(data), size);
    out_datagrams.push_back(std::move(packet));
    lsquic_conn_want_datagram_write(conn, 1);
    Process();
    return true;
  }

  void Close() {
    if (closing) {
      return;
    }
    closing = true;
    if (resolver != nullptr) {
      uv_cancel(reinterpret_cast<uv_req_t*>(resolver));
      resolver = nullptr;
    }
    resolving = false;

    if (conn != nullptr) {
      lsquic_conn_t* conn_to_close = conn;
      conn = nullptr;
      lsquic_conn_close(conn_to_close);
    }
    if (engine != nullptr) {
      lsquic_engine_destroy(engine);
      engine = nullptr;
    }
    if (ssl_ctx != nullptr) {
      SSL_CTX_free(ssl_ctx);
      ssl_ctx = nullptr;
    }
    if (control != nullptr) {
      uv_read_stop(reinterpret_cast<uv_stream_t*>(control));
      uv_close(reinterpret_cast<uv_handle_t*>(control),
               [](uv_handle_t* handle) {
                 delete reinterpret_cast<uv_tcp_t*>(handle);
               });
      control = nullptr;
    }
    if (udp != nullptr) {
      uv_udp_recv_stop(udp);
      uv_close(reinterpret_cast<uv_handle_t*>(udp), DeleteUdp);
      udp = nullptr;
    }
    if (timer != nullptr) {
      uv_timer_stop(timer);
      uv_close(reinterpret_cast<uv_handle_t*>(timer), DeleteTimer);
      timer = nullptr;
    }

    if (active.empty() && waiting.empty()) {
      NotifyClosed();
      return;
    }
    for (auto& [ptr, state] : active) {
      NotifyDone(*state, UV_ECANCELED, "QUIC 连接已关闭");
    }
    for (auto& state : waiting) {
      NotifyDone(*state, UV_ECANCELED, "QUIC 连接已关闭");
    }
    active.clear();
    waiting.clear();
    by_id.clear();
    NotifyClosed();
  }

  void FailConnection(int error, const std::string& message) {
    if (closing) {
      return;
    }
    for (auto& [ptr, state] : active) {
      NotifyDone(*state, error, message);
    }
    for (auto& state : waiting) {
      NotifyDone(*state, error, message);
    }
    Close();
  }

  void NotifyDone(RequestState& state, int error, const std::string& message) {
    if (state.done) {
      return;
    }
    state.done = true;
    if (state.on_done) {
      // 上层回调可能释放 QuicClient（例如重定向/失败），这里持有 Impl，
      // 保证回调返回后 lsquic 的 OnClose/OnRead 栈仍能安全访问成员。
      std::shared_ptr<Impl> keep_alive = shared_from_this();
      state.on_done(error, message);
    }
  }

  void CancelRequest(uint64_t request_id) {
    auto it = by_id.find(request_id);
    if (it == by_id.end()) {
      return;
    }
    RequestState* state = it->second;
    if (state->done) {
      if (!conn_closed && state->stream != nullptr) {
        lsquic_stream_close(state->stream);
      }
      return;
    }
    NotifyDone(*state, UV_ECANCELED, "HTTP/3 请求已取消");
    if (state->stream != nullptr) {
      if (!conn_closed) {
        lsquic_stream_close(state->stream);
      }
      return;
    }
    // 尚未创建 stream：直接从等待队列移除。
    std::unique_ptr<RequestState> owned;
    for (auto wait_it = waiting.begin(); wait_it != waiting.end(); ++wait_it) {
      if (wait_it->get() == state) {
        owned = std::move(*wait_it);
        waiting.erase(wait_it);
        break;
      }
    }
    by_id.erase(it);
    ReleaseState(std::move(owned));
  }

  void NotifyClosed() {
    if (closed_notified) {
      return;
    }
    closed_notified = true;
    if (on_closed) {
      on_closed();
    }
  }

  bool IsReady() const {
    return handshake_done && conn != nullptr && !closing && !conn_closed;
  }

  bool IsIdle() const {
    return waiting.empty() && active.empty();
  }

  bool Matches(const Options& options) const {
    return options.host == conn_options.host &&
           options.port == conn_options.port &&
           options.verify_peer == conn_options.verify_peer &&
           options.ca_file == conn_options.ca_file &&
           options.ca_path == conn_options.ca_path;
  }

  void Pump() {
    if (conn == nullptr || closing) {
      return;
    }
    for (;;) {
      RequestState* next = nullptr;
      for (auto& state : waiting) {
        if (!state->stream_requested) {
          next = state.get();
          break;
        }
      }
      if (next == nullptr) {
        return;
      }
      next->stream_requested = true;
      lsquic_conn_make_stream(conn);
    }
  }

  void Process() {
    if (closing || engine == nullptr) {
      return;
    }
    lsquic_engine_process_conns(engine);
    int diff = 0;
    if (lsquic_engine_earliest_adv_tick(engine, &diff) && timer != nullptr) {
      uint64_t delay_ms =
          diff <= 0 ? 1 : static_cast<uint64_t>(diff) / 1000 + 1;
      uv_timer_start(timer, OnTimer, delay_ms, 0);
    }
  }

  void OnRecvPacket(ssize_t nread, const sockaddr* address) {
    if (closing || engine == nullptr || nread <= 0) {
      return;
    }
    lsquic_engine_packet_in(
        engine, reinterpret_cast<const unsigned char*>(read_buffer.data()),
        static_cast<size_t>(nread),
        reinterpret_cast<const sockaddr*>(&local_addr), address, this, 0);
    Process();
  }

  // ---- 请求 ------------------------------------------------------------
  void BuildHeaders(RequestState& state) {
    std::string& buf = state.header_buf;
    auto& spans = state.header_spans;
    buf.clear();
    spans.clear();
    buf.reserve(512);
    spans.reserve(16);

    auto add = [&buf, &spans](std::string_view name, std::string_view value) {
      RequestState::HeaderSpan span;
      span.name_offset = buf.size();
      span.name_length = name.size();
      buf.append(name);
      span.value_offset = buf.size();
      span.value_length = value.size();
      buf.append(value);
      spans.push_back(span);
    };
    const Options& options = state.options;
    const std::string authority =
        options.port == 443
            ? options.host
            : (options.host + ":" + std::to_string(options.port));
    add(":method", options.method);
    add(":authority", authority);
    add(":scheme", "https");
    add(":path", options.path.empty() ? "/" : options.path);
    bool has_ua = false;
    bool has_content_length = false;
    for (const auto& [name, value] : options.headers) {
      if (name.empty() || (name.front() == ':' && name != ":protocol")) {
        continue;
      }
      if (name == "host" || name == "connection") {
        continue;
      }
      if (name == "user-agent") {
        has_ua = true;
      }
      if (name == "content-length") {
        has_content_length = true;
      }
      add(name, value);
    }
    if (!has_ua) {
      add("user-agent", state.options.user_agent.empty()
                            ? default_user_agent
                            : state.options.user_agent);
    }
    if (!has_content_length &&
        (!options.body.empty() || options.method == "POST" ||
         options.method == "PUT" || options.method == "PATCH")) {
      const std::string length = std::to_string(options.body.size());
      add("content-length", length);
    }
    state.header_array.resize(spans.size());
    for (size_t i = 0; i < spans.size(); ++i) {
      const RequestState::HeaderSpan& span = spans[i];
      lsxpack_header_set_offset2(&state.header_array[i], buf.data(),
                                 span.name_offset, span.name_length,
                                 span.value_offset, span.value_length);
    }
  }

  bool SendHeaders(RequestState& state, lsquic_stream_t* stream_in) {
    BuildHeaders(state);
    lsquic_http_headers_t headers{};
    headers.count = static_cast<int>(state.header_array.size());
    headers.headers = state.header_array.data();
    const bool is_connect = state.options.method == "CONNECT";
    const int end_stream =
        (state.options.body.empty() && !is_connect) ? 1 : 0;
    if (lsquic_stream_send_headers(stream_in, &headers, end_stream) != 0) {
      NotifyDone(state, errno == 0 ? 1 : errno, "发送 HTTP/3 请求头失败");
      return false;
    }
    state.headers_sent = true;
    if (!state.options.body.empty()) {
      size_t written = 0;
      while (written < state.options.body.size()) {
        const ssize_t count =
            lsquic_stream_write(stream_in, state.options.body.data() + written,
                                state.options.body.size() - written);
        if (count <= 0) {
          NotifyDone(state, errno == 0 ? 1 : errno,
                     "发送 HTTP/3 请求体失败");
          return false;
        }
        written += static_cast<size_t>(count);
      }
      lsquic_stream_shutdown(stream_in, 1);
    }
    return true;
  }

  // ---- 回调 ------------------------------------------------------------
  static lsquic_conn_ctx_t* OnNewConn(void* ctx, lsquic_conn_t* conn_in) {
    Impl* self = Self(ctx);
    self->conn = conn_in;
    return reinterpret_cast<lsquic_conn_ctx_t*>(self);
  }

  static void OnDatagram(lsquic_conn_t* conn, const void* buf, size_t size) {
    Impl* self = reinterpret_cast<Impl*>(lsquic_conn_get_ctx(conn));
    if (self == nullptr || self->closing) {
      return;
    }
    const auto* p = static_cast<const unsigned char*>(buf);
    const auto* end = p + size;
    uint64_t quarter_stream = 0;
    uint64_t context_id = 0;
    if (!ReadVarint(&p, end, &quarter_stream) ||
        !ReadVarint(&p, end, &context_id)) {
      return;
    }
    if (self->masque_stream != nullptr &&
        quarter_stream * 4 !=
            static_cast<uint64_t>(lsquic_stream_id(self->masque_stream))) {
      return;
    }
    if (self->conn_options.on_datagram) {
      self->conn_options.on_datagram(
          reinterpret_cast<const char*>(p),
          static_cast<size_t>(end - p));
    }
  }

  static ssize_t OnDgWrite(lsquic_conn_t* conn, void* buf, size_t size) {
    Impl* self = reinterpret_cast<Impl*>(lsquic_conn_get_ctx(conn));
    if (self == nullptr || self->closing || self->out_datagrams.empty()) {
      return 0;
    }
    std::string& packet = self->out_datagrams.front();
    const size_t count = std::min(size, packet.size());
    std::memcpy(buf, packet.data(), count);
    if (count == packet.size()) {
      self->out_datagrams.pop_front();
    } else {
      packet.erase(0, count);
    }
    return static_cast<ssize_t>(count);
  }

  static void OnHskDone(lsquic_conn_t* conn_in, enum lsquic_hsk_status status) {
    Impl* self = reinterpret_cast<Impl*>(lsquic_conn_get_ctx(conn_in));
    if (self == nullptr || self->closing) {
      return;
    }
    if (self->conn != nullptr && self->conn != conn_in) {
      return;  // 已切换到新连接，忽略旧连接的延迟回调
    }
    if (status == LSQ_HSK_FAIL) {
      self->FailConnection(1, "QUIC 握手失败");
      return;
    }
    if (status == LSQ_HSK_RESUMED_FAIL) {
      self->FailConnection(1, "QUIC 会话恢复失败");
      return;
    }
    self->handshake_done = true;
    self->handshake_resumed = status == LSQ_HSK_RESUMED_OK;
    if (self->ssl_handle != nullptr) {
      self->early_data_accepted =
          SSL_early_data_accepted(self->ssl_handle) != 0;
      self->early_data_reason = SSL_early_data_reason_string(
          SSL_get_early_data_reason(self->ssl_handle));
    }
    self->Pump();
  }

  static const char* ConnStatusName(enum LSQUIC_CONN_STATUS status) {
    switch (status) {
      case LSCONN_ST_HSK_IN_PROGRESS:
        return "handshake-in-progress";
      case LSCONN_ST_CONNECTED:
        return "connected";
      case LSCONN_ST_HSK_FAILURE:
        return "handshake-failure";
      case LSCONN_ST_GOING_AWAY:
        return "going-away";
      case LSCONN_ST_TIMED_OUT:
        return "timed-out";
      case LSCONN_ST_RESET:
        return "reset";
      case LSCONN_ST_USER_ABORTED:
        return "user-aborted";
      case LSCONN_ST_ERROR:
        return "error";
      case LSCONN_ST_CLOSED:
        return "closed";
      case LSCONN_ST_PEER_GOING_AWAY:
        return "peer-going-away";
      case LSCONN_ST_VERNEG_FAILURE:
        return "version-negotiation-failure";
    }
    return "unknown";
  }

  static void OnConnClosed(lsquic_conn_t* conn_in) {
    Impl* self = reinterpret_cast<Impl*>(lsquic_conn_get_ctx(conn_in));
    if (self == nullptr) {
      return;
    }
    if (self->conn != nullptr && self->conn != conn_in) {
      return;  // 已切换到新连接，忽略旧连接的延迟回调
    }
    if (self->conn == conn_in) {
      self->conn = nullptr;
    }
    self->conn_closed = true;
    if (!self->closing) {
      char errbuf[512] = {};
      const enum LSQUIC_CONN_STATUS status =
          lsquic_conn_status(conn_in, errbuf, sizeof(errbuf));
      std::string message;
      if (!self->handshake_done && self->resume_attempted) {
        message = "QUIC 会话恢复失败";
      } else {
        message = "QUIC 连接已关闭(";
        message += ConnStatusName(status);
        if (errbuf[0] != '\0') {
          message += ": ";
          message += errbuf;
        }
        message += ")";
      }
      if (self->udp_send_error != 0) {
        message = std::string("QUIC UDP 发送失败: ") +
                  uv_strerror(self->udp_send_error);
      }
      for (auto& [ptr, state] : self->active) {
        self->NotifyDone(*state, 1, message);
      }
      for (auto& state : self->waiting) {
        self->NotifyDone(*state, 1, message);
      }
    }
    self->NotifyClosed();
  }

  static lsquic_stream_ctx_t* OnNewStream(void* ctx,
                                          lsquic_stream_t* stream_in) {
    Impl* self = Self(ctx);
    if (self == nullptr || self->closing) {
      return nullptr;
    }
    if (lsquic_stream_is_pushed(stream_in)) {
      lsquic_stream_refuse_push(stream_in);
      return nullptr;
    }
    RequestState* state = nullptr;
    for (auto it = self->waiting.begin(); it != self->waiting.end(); ++it) {
      if ((*it)->stream_requested) {
        auto owned = std::move(*it);
        self->waiting.erase(it);
        state = owned.get();
        self->active[state] = std::move(owned);
        break;
      }
    }
    if (state == nullptr) {
      return nullptr;
    }
    state->owner = self;
    state->stream_requested = false;
    state->stream = stream_in;
    lsquic_stream_wantwrite(stream_in, 1);
    lsquic_stream_wantread(stream_in, 1);
    return reinterpret_cast<lsquic_stream_ctx_t*>(state);
  }

  static void OnWrite(lsquic_stream_t* stream_in, lsquic_stream_ctx_t* ctx) {
    auto* state = reinterpret_cast<RequestState*>(ctx);
    if (state == nullptr || state->owner == nullptr || state->done) {
      return;
    }
    Impl* self = state->owner;
    if (self->closing) {
      return;
    }
    if (!state->headers_sent) {
      if (!self->SendHeaders(*state, stream_in)) {
        if (!self->conn_closed) {
          lsquic_stream_close(stream_in);
        }
        return;
      }
    }
    if (state->options.body.empty()) {
      lsquic_stream_shutdown(stream_in, 1);
    }
    lsquic_stream_wantwrite(stream_in, 0);
  }

  static void OnRead(lsquic_stream_t* stream_in, lsquic_stream_ctx_t* ctx) {
    auto* state = reinterpret_cast<RequestState*>(ctx);
    if (state == nullptr || state->owner == nullptr || state->done) {
      return;
    }
    Impl* self = state->owner;
    if (self->closing) {
      return;
    }
    for (;;) {
      const ssize_t count = lsquic_stream_read(
          stream_in, self->read_buffer.data(), self->read_buffer.size());
      if (count > 0) {
        if (state->options.method == "CONNECT" &&
            self->masque_stream == nullptr) {
          self->masque_stream = stream_in;
        }
        if (state->on_data) {
          state->on_data(self->read_buffer.data(),
                         static_cast<size_t>(count));
        }
        continue;
      }
      if (count == 0) {
        // 收到 FIN：关闭读方向，等 on_close 统一收尾，避免在流关闭前
        // 就触发 done 回调导致连接被上层提前回收。
        lsquic_stream_shutdown(stream_in, 0);
        return;
      }
      if (errno == EWOULDBLOCK || errno == EAGAIN) {
        return;
      }
      self->NotifyDone(*state, errno == 0 ? 1 : errno,
                       "QUIC 流读取失败");
      if (!self->conn_closed) {
        lsquic_stream_close(stream_in);
      }
      return;
    }
  }

  static void OnClose(lsquic_stream_t* /*stream*/, lsquic_stream_ctx_t* ctx) {
    auto* state = reinterpret_cast<RequestState*>(ctx);
    if (state == nullptr || state->owner == nullptr) {
      return;
    }
    Impl* self = state->owner;
    if (self->closing) {
      return;
    }
    const uint64_t id = state->id;
    self->NotifyDone(*state, 0, std::string());
    auto owned = std::move(self->active[state]);
    self->active.erase(state);
    self->by_id.erase(id);
    self->ReleaseState(std::move(owned));
    if (self->active.empty()) {
      self->MaybeMigrate();
    }
  }
};

// The public wrappers are defined here so Impl can stay private.
QuicClient::QuicClient(uv_loop_t* loop)
    : impl_(std::make_shared<Impl>(loop)) {}

QuicClient::~QuicClient() { impl_->Close(); }

uint64_t QuicClient::Start(Options options,
                           DataCallback on_data,
                           DoneCallback on_done,
                           ClosedCallback on_closed) {
  return impl_->Start(std::move(options), std::move(on_data),
                      std::move(on_done), std::move(on_closed));
}

uint64_t QuicClient::StartRequest(Options options,
                                  DataCallback on_data,
                                  DoneCallback on_done) {
  return impl_->StartRequest(std::move(options), std::move(on_data),
                             std::move(on_done));
}

void QuicClient::CancelRequest(uint64_t request_id) {
  impl_->CancelRequest(request_id);
}

bool QuicClient::Ready() const { return impl_->IsReady(); }

bool QuicClient::Idle() const { return impl_->IsIdle(); }

bool QuicClient::Matches(const Options& options) const {
  return impl_->Matches(options);
}

void QuicClient::Close() { impl_->Close(); }

bool QuicClient::SendDatagram(const void* data, size_t size) {
  return impl_->SendDatagram(data, size);
}

}  // namespace net
