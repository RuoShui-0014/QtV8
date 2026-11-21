#include "network/tls_engine.h"

#include <brotli/decode.h>
#include <openssl/err.h>
#include <openssl/pool.h>
#include <openssl/ssl.h>
#include <zlib.h>
#include <zstd.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <utility>

namespace net {
namespace {

// ---------------------------------------------------------------------------
// 证书压缩（RFC 8879）：只实现客户端需要的解压方向。
// ---------------------------------------------------------------------------
int ZlibDecompress(SSL* /*ssl*/,
                   CRYPTO_BUFFER** out,
                   size_t uncompressed_len,
                   const uint8_t* in,
                   size_t in_len) {
  uint8_t* data = nullptr;
  CRYPTO_BUFFER* buffer = CRYPTO_BUFFER_alloc(&data, uncompressed_len);
  if (buffer == nullptr) {
    return 0;
  }
  uLongf length = static_cast<uLongf>(uncompressed_len);
  if (uncompress(data, &length, in, static_cast<uLong>(in_len)) != Z_OK ||
      length != uncompressed_len) {
    CRYPTO_BUFFER_free(buffer);
    return 0;
  }
  *out = buffer;
  return 1;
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

int ZstdDecompress(SSL* /*ssl*/,
                   CRYPTO_BUFFER** out,
                   size_t uncompressed_len,
                   const uint8_t* in,
                   size_t in_len) {
  uint8_t* data = nullptr;
  CRYPTO_BUFFER* buffer = CRYPTO_BUFFER_alloc(&data, uncompressed_len);
  if (buffer == nullptr) {
    return 0;
  }
  const size_t decoded = ZSTD_decompress(data, uncompressed_len, in, in_len);
  if (ZSTD_isError(decoded) || decoded != uncompressed_len) {
    CRYPTO_BUFFER_free(buffer);
    return 0;
  }
  *out = buffer;
  return 1;
}

// 按指纹声明注册证书压缩算法（Chrome 只声明 brotli）。
void RegisterCertCompression(SSL_CTX* ctx, const TlsFingerprint& fingerprint) {
  for (uint16_t algorithm : fingerprint.cert_compression_algorithms) {
    switch (algorithm) {
      case 1:
        SSL_CTX_add_cert_compression_alg(ctx, 1, nullptr, ZlibDecompress);
        break;
      case 2:
        SSL_CTX_add_cert_compression_alg(ctx, 2, nullptr, BrotliDecompress);
        break;
      case 3:
        SSL_CTX_add_cert_compression_alg(ctx, 3, nullptr, ZstdDecompress);
        break;
      default:
        break;
    }
  }
}

// ---------------------------------------------------------------------------
// keylog：BoringSSL 的回调没有 user data，用一个进程级文件路径。
// ---------------------------------------------------------------------------
std::mutex g_keylog_mutex;
std::string g_keylog_path;

void KeyLogCallback(const SSL* /*ssl*/, const char* line) {
  std::lock_guard<std::mutex> lock(g_keylog_mutex);
  if (g_keylog_path.empty()) {
    return;
  }
  std::ofstream file(g_keylog_path, std::ios::binary | std::ios::app);
  if (!file) {
    return;
  }
  file.write(line, static_cast<std::streamsize>(std::strlen(line)));
  file.put('\n');
}

std::string SslErrorString(const std::string& prefix, int ssl_error) {
  std::string result = prefix;
  result += " (SSL_ERROR " + std::to_string(ssl_error) + ")";
  const unsigned long code = ERR_get_error();
  if (code != 0) {
    char buffer[256];
    ERR_error_string_n(code, buffer, sizeof(buffer));
    result += ": ";
    result += buffer;
  }
  return result;
}

bool IsIpLiteral(const std::string& host) {
  if (host.empty()) {
    return false;
  }
  // 含冒号按 IPv6 处理（SNI 不允许 IP 字面量）。
  if (host.find(':') != std::string::npos) {
    return true;
  }
  bool has_dot = false;
  for (char c : host) {
    if (c == '.') {
      has_dot = true;
      continue;
    }
    if (c < '0' || c > '9') {
      return false;
    }
  }
  return has_dot;
}

}  // namespace

// ---------------------------------------------------------------------------
// SSL_CTX 缓存：同一种指纹/校验配置的上下文复用，避免每个连接都重新解析
// 密码套件列表（握手性能的关键之一）。SSL_CTX 在 BoringSSL 内是引用计数的，
// SSL_new() 会自行持有一份引用；缓存里的引用与进程同寿命。
// ---------------------------------------------------------------------------
std::mutex g_context_mutex;
std::unordered_map<std::string, SSL_CTX*>* ContextCache() {
  static auto* cache = new std::unordered_map<std::string, SSL_CTX*>();
  return cache;
}

std::string ContextKey(const TlsEngineOptions& options) {
  std::string key = "v1|";
  const TlsFingerprint* fingerprint = options.fingerprint;
  if (fingerprint != nullptr) {
    for (uint16_t value : fingerprint->cipher_suites) {
      key += std::to_string(value);
      key += ',';
    }
    key += '|';
    for (uint16_t value : fingerprint->supported_groups) {
      key += std::to_string(value);
      key += ',';
    }
    key += '|';
    for (uint16_t value : fingerprint->signature_algorithms) {
      key += std::to_string(value);
      key += ',';
    }
    key += '|';
    for (const std::string& proto : fingerprint->alpn) {
      key += proto;
      key += ',';
    }
    key += '|';
    key += fingerprint->grease ? '1' : '0';
    key += '|';
    for (uint16_t value : fingerprint->cert_compression_algorithms) {
      key += std::to_string(value);
      key += ',';
    }
  }
  key += "|verify=";
  key += options.verify_peer ? '1' : '0';
  key += "|ca=";
  key += options.ca_file;
  key += '|';
  key += options.ca_path;
  return key;
}

SSL_CTX* CreateContext(const TlsEngineOptions& options, std::string* error) {
  SSL_CTX* ctx = SSL_CTX_new(TLS_method());
  if (ctx == nullptr) {
    *error = SslErrorString("创建 SSL_CTX 失败", 0);
    return nullptr;
  }
  SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION);
  SSL_CTX_set_max_proto_version(ctx, TLS1_3_VERSION);
  if (options.verify_peer) {
    SSL_CTX_set_verify(ctx, SSL_VERIFY_PEER, nullptr);
    if (!options.ca_file.empty() || !options.ca_path.empty()) {
      const char* ca_file =
          options.ca_file.empty() ? nullptr : options.ca_file.c_str();
      const char* ca_path =
          options.ca_path.empty() ? nullptr : options.ca_path.c_str();
      if (SSL_CTX_load_verify_locations(ctx, ca_file, ca_path) != 1) {
        *error = "加载 CA 证书失败: " +
                 (options.ca_file.empty() ? options.ca_path : options.ca_file);
        SSL_CTX_free(ctx);
        return nullptr;
      }
    } else {
      SSL_CTX_set_default_verify_paths(ctx);
    }
  } else {
    SSL_CTX_set_verify(ctx, SSL_VERIFY_NONE, nullptr);
  }

  if (options.enable_keylog && !options.keylog_file.empty()) {
    {
      std::lock_guard<std::mutex> lock(g_keylog_mutex);
      g_keylog_path = options.keylog_file;
    }
    SSL_CTX_set_keylog_callback(ctx, KeyLogCallback);
  } else {
    std::lock_guard<std::mutex> lock(g_keylog_mutex);
    g_keylog_path.clear();
  }

  if (options.fingerprint != nullptr) {
    // 证书压缩必须在 SSL_new 之前注册（影响 compress_certificate 扩展）。
    RegisterCertCompression(ctx, *options.fingerprint);
    std::string apply_error;
    if (!ApplyTlsFingerprintContext(ctx, *options.fingerprint, &apply_error)) {
      *error = "应用 TLS 指纹失败: " + apply_error;
      SSL_CTX_free(ctx);
      return nullptr;
    }
  }
  return ctx;
}

SSL_CTX* AcquireContext(const TlsEngineOptions& options, std::string* error) {  const bool cacheable =
      !(options.enable_keylog && !options.keylog_file.empty());
  const std::string key = ContextKey(options);
  if (cacheable) {
    std::lock_guard<std::mutex> lock(g_context_mutex);
    auto it = ContextCache()->find(key);
    if (it != ContextCache()->end()) {
      return it->second;
    }
  }
  SSL_CTX* ctx = CreateContext(options, error);
  if (ctx == nullptr) {
    return nullptr;
  }
  if (cacheable) {
    std::lock_guard<std::mutex> lock(g_context_mutex);
    auto [it, inserted] = ContextCache()->emplace(key, ctx);
    if (!inserted) {
      SSL_CTX_free(ctx);
      return it->second;
    }
  }
  return ctx;
}

// ---------------------------------------------------------------------------
// 客户端 TLS 会话缓存：按 host + 指纹名缓存 SSL_SESSION。命中后新连接走
// resumption（TLS 1.2 session id / TLS 1.3 PSK），省一次完整握手。
// ---------------------------------------------------------------------------
namespace {

std::mutex g_session_mutex;

std::unordered_map<std::string, SSL_SESSION*>* SessionCache() {
  // 与进程同寿命；每个条目持有一份 SSL_SESSION 引用。
  static auto* cache = new std::unordered_map<std::string, SSL_SESSION*>();
  return cache;
}

std::string SessionCacheKey(const TlsEngineOptions& options) {
  if (options.host.empty()) {
    return {};
  }
  std::string key = options.host;
  key += '|';
  key += options.fingerprint != nullptr ? options.fingerprint->name : "default";
  return key;
}

SSL_SESSION* AcquireSession(const std::string& key) {
  if (key.empty()) {
    return nullptr;
  }
  std::lock_guard<std::mutex> lock(g_session_mutex);
  auto& cache = *SessionCache();
  auto it = cache.find(key);
  if (it == cache.end()) {
    return nullptr;
  }
  // 在锁内 up_ref，避免与 SaveSession 的淘汰竞争。
  if (SSL_SESSION_up_ref(it->second) != 1) {
    return nullptr;
  }
  return it->second;
}

// 接管 session 所有权（SSL_get1_session 的引用）。
void SaveSession(const std::string& key, SSL_SESSION* session) {
  if (session == nullptr) {
    return;
  }
  if (key.empty()) {
    SSL_SESSION_free(session);
    return;
  }
  std::lock_guard<std::mutex> lock(g_session_mutex);
  auto& cache = *SessionCache();
  auto it = cache.find(key);
  if (it != cache.end()) {
    if (it->second == session) {
      SSL_SESSION_free(session);
      return;
    }
    SSL_SESSION_free(it->second);
    it->second = session;
    return;
  }
  if (cache.size() >= 64) {
    auto oldest = cache.begin();
    SSL_SESSION_free(oldest->second);
    cache.erase(oldest);
  }
  cache.emplace(key, session);
}

}  // namespace

// ===========================================================================
// Impl
// ===========================================================================
struct TlsEngine::Impl {
  TlsEngineOptions options;
  SSL_CTX* ctx{nullptr};
  SSL* ssl{nullptr};
  BIO* rbio{nullptr};
  BIO* wbio{nullptr};

  bool handshake_done{false};
  bool session_cache_enabled{false};
  std::string session_key;
  // 握手期间把缓存里的 session 钉住，避免并发淘汰导致悬空。
  SSL_SESSION* pinned_session{nullptr};
  std::string output;
  std::string alpn;
  std::string tls_version{"-"};
  std::string client_hello;
  ClientHelloInfo hello_info;
  bool hello_parsed{false};
  std::string ja3_cache;

  void DrainCiphertext() {
    if (wbio == nullptr) {
      return;
    }
    // 直接读进 output 的尾部（避免 stack buffer -> append 的第二次拷贝）。
    for (;;) {
      const size_t pending = static_cast<size_t>(BIO_ctrl_pending(wbio));
      if (pending == 0) {
        break;
      }
      const size_t old_size = output.size();
      output.resize(old_size + pending);
      const int count =
          BIO_read(wbio, output.data() + old_size, static_cast<int>(pending));
      if (count <= 0) {
        output.resize(old_size);
        break;
      }
      output.resize(old_size + static_cast<size_t>(count));
      // 握手完成前的所有输出都属于 ClientHello 流，供 JA3 计算。
      if (!handshake_done && client_hello.size() < 32768) {
        client_hello.append(output.data() + old_size,
                            static_cast<size_t>(count));
      }
    }
  }

  void ParseClientHello() {
    if (hello_parsed) {
      return;
    }
    std::string ignored;
    if (ja3::ParseClientHello(client_hello, &hello_info, &ignored)) {
      ja3_cache = ja3::ComputeJa3(hello_info);
      hello_parsed = true;
    }
  }

  void OnHandshakeDone() {
    handshake_done = true;
    if (pinned_session != nullptr) {
      SSL_SESSION_free(pinned_session);
      pinned_session = nullptr;
    }
    const uint8_t* alpn_data = nullptr;
    unsigned alpn_length = 0;
    SSL_get0_alpn_selected(ssl, &alpn_data, &alpn_length);
    if (alpn_data != nullptr) {
      alpn.assign(reinterpret_cast<const char*>(alpn_data), alpn_length);
    }
    tls_version = SSL_get_version(ssl);
    ParseClientHello();
  }
};

// ===========================================================================
// TlsEngine
// ===========================================================================
TlsEngine::TlsEngine() : impl_(std::make_unique<Impl>()) {}

TlsEngine::~TlsEngine() {
  if (impl_->ssl != nullptr) {
    if (impl_->handshake_done && impl_->session_cache_enabled) {
      // 握手后（尤其是 TLS 1.3 NewSessionTicket 已处理）保存最新会话，
      // 下次建连即可走 resumption。
      SSL_SESSION* session = SSL_get1_session(impl_->ssl);
      if (session != nullptr && SSL_SESSION_is_resumable(session) == 0) {
        // TLS 1.3 的 NewSessionTicket 是握手后的记录：若前面的 SSL_read 只取到
        // 响应体，ticket 仍在 SSL 内部/输入缓冲里。关连接前再泵一次，
        // 让 BoringSSL 处理这些后置记录（不消费应用数据即可）。
        SSL_SESSION_free(session);
        char dummy = 0;
        ERR_clear_error();
        SSL_read(impl_->ssl, &dummy, 1);
        session = SSL_get1_session(impl_->ssl);
      }
      if (session != nullptr) {
        SaveSession(impl_->session_key, session);
      }
    }
    if (impl_->pinned_session != nullptr) {
      SSL_SESSION_free(impl_->pinned_session);
      impl_->pinned_session = nullptr;
    }
    SSL_free(impl_->ssl);
  }
  // ctx 由进程级缓存持有，这里不能释放。
}

bool TlsEngine::Init(const TlsEngineOptions& options, std::string* error) {
  Impl& impl = *impl_;
  impl.options = options;

  impl.ctx = AcquireContext(options, error);
  if (impl.ctx == nullptr) {
    return false;
  }

  impl.ssl = SSL_new(impl.ctx);
  if (impl.ssl == nullptr) {
    *error = SslErrorString("创建 SSL 失败", 0);
    return false;
  }
  impl.rbio = BIO_new(BIO_s_mem());
  impl.wbio = BIO_new(BIO_s_mem());
  if (impl.rbio == nullptr || impl.wbio == nullptr) {
    *error = "创建 TLS BIO 失败";
    return false;
  }
  SSL_set_bio(impl.ssl, impl.rbio, impl.wbio);

  // 会话恢复：命中缓存则让本次 ClientHello 携带 session/ticket。
  impl.session_cache_enabled = options.enable_session_cache;
  impl.session_key = SessionCacheKey(options);
  if (impl.session_cache_enabled) {
    SSL_SESSION* session = AcquireSession(impl.session_key);
    if (session != nullptr) {
      impl.pinned_session = session;
      SSL_set_session(impl.ssl, session);
    }
  }

  if (!options.host.empty() && !IsIpLiteral(options.host)) {
    SSL_set_tlsext_host_name(impl.ssl, options.host.c_str());
    if (options.verify_peer) {
      SSL_set1_host(impl.ssl, options.host.c_str());
    }
  }

  // 逐连接才能设置的指纹项（扩展随机排列/ECH grease/ALPS/key_share…）。
  if (options.fingerprint != nullptr) {
    std::string apply_error;
    if (!ApplyTlsFingerprintConnection(impl.ssl, *options.fingerprint,
                                       options.alps_settings, &apply_error)) {
      *error = "应用 TLS 指纹失败: " + apply_error;
      return false;
    }
  }
  // 覆写 ALPN（用于强制 HTTP/1.1 或自定义协议列表）。
  if (!options.alpn_override.empty()) {
    std::string wire;
    for (const std::string& proto : options.alpn_override) {
      wire.push_back(static_cast<char>(proto.size()));
      wire += proto;
    }
    SSL_set_alpn_protos(impl.ssl, reinterpret_cast<const uint8_t*>(wire.data()),
                        static_cast<unsigned>(wire.size()));
  } else if (options.fingerprint == nullptr) {
    static const char kDefaultAlpn[] = "\x02h2\x08http/1.1";
    SSL_set_alpn_protos(impl.ssl,
                        reinterpret_cast<const uint8_t*>(kDefaultAlpn),
                        sizeof(kDefaultAlpn) - 1);
  }

  SSL_set_connect_state(impl.ssl);
  return true;
}

TlsEngine::Status TlsEngine::Handshake(std::string* error) {
  Impl& impl = *impl_;
  if (impl.ssl == nullptr) {
    *error = "TLS 引擎未初始化";
    return Status::kError;
  }
  ERR_clear_error();
  const int result = SSL_do_handshake(impl.ssl);
  impl.DrainCiphertext();
  // 握手未完成也要能算指纹（离线测试/提前观测）。
  impl.ParseClientHello();
  if (result == 1) {
    impl.OnHandshakeDone();
    return Status::kOk;
  }
  const int ssl_error = SSL_get_error(impl.ssl, result);
  if (ssl_error == SSL_ERROR_WANT_READ) {
    return Status::kWantRead;
  }
  if (ssl_error == SSL_ERROR_WANT_WRITE) {
    return Status::kWantWrite;
  }
  *error = SslErrorString("TLS 握手失败", ssl_error);
  return Status::kError;
}

TlsEngine::Status TlsEngine::Read(char* buffer,
                                  size_t capacity,
                                  size_t* bytes_read,
                                  std::string* error) {
  Impl& impl = *impl_;
  *bytes_read = 0;
  if (impl.ssl == nullptr || !impl.handshake_done) {
    *error = "TLS 握手尚未完成";
    return Status::kWantRead;
  }
  ERR_clear_error();
  const int count = SSL_read(
      impl.ssl, buffer, static_cast<int>(std::min<size_t>(capacity, 1u << 20)));
  if (count > 0) {
    *bytes_read = static_cast<size_t>(count);
    return Status::kOk;
  }
  const int ssl_error = SSL_get_error(impl.ssl, count);
  switch (ssl_error) {
    case SSL_ERROR_WANT_READ:
      return Status::kWantRead;
    case SSL_ERROR_WANT_WRITE:
      return Status::kWantWrite;
    case SSL_ERROR_ZERO_RETURN:
      return Status::kClosed;
    default:
      *error = SslErrorString("TLS 读取失败", ssl_error);
      return Status::kError;
  }
}

bool TlsEngine::Write(const char* data, size_t size, std::string* error) {
  Impl& impl = *impl_;
  if (impl.ssl == nullptr || !impl.handshake_done) {
    *error = "TLS 握手尚未完成";
    return false;
  }
  const char* cursor = data;
  size_t remaining = size;
  while (remaining > 0) {
    ERR_clear_error();
    const int chunk = static_cast<int>(std::min<size_t>(remaining, 1u << 20));
    const int written = SSL_write(impl.ssl, cursor, chunk);
    impl.DrainCiphertext();
    if (written > 0) {
      cursor += written;
      remaining -= static_cast<size_t>(written);
      continue;
    }
    const int ssl_error = SSL_get_error(impl.ssl, written);
    if (ssl_error == SSL_ERROR_WANT_WRITE) {
      continue;
    }
    if (ssl_error == SSL_ERROR_WANT_READ) {
      *error = "TLS 写入需要读取对端数据";
      return false;
    }
    *error = SslErrorString("TLS 写入失败", ssl_error);
    return false;
  }
  return true;
}

void TlsEngine::FeedCiphertext(const char* data, size_t size) {
  Impl& impl = *impl_;
  if (impl.rbio == nullptr || size == 0) {
    return;
  }
  BIO_write(impl.rbio, data, static_cast<int>(size));
}

void TlsEngine::DrainOutput(std::string* out) {
  Impl& impl = *impl_;
  if (impl.output.empty()) {
    return;
  }
  // 目标为空时直接交换缓冲区（零拷贝），并把旧缓冲留给 engine 复用。
  if (out->empty()) {
    out->swap(impl.output);
    impl.output.clear();
  } else {
    out->append(impl.output);
    impl.output.clear();
  }
}

bool TlsEngine::handshake_done() const {
  return impl_->handshake_done;
}

const std::string& TlsEngine::alpn() const {
  return impl_->alpn;
}

bool TlsEngine::session_reused() const {
  return impl_->ssl != nullptr && SSL_session_reused(impl_->ssl) != 0;
}

const std::string& TlsEngine::tls_version() const {
  return impl_->tls_version;
}

const std::string& TlsEngine::client_hello() const {
  return impl_->client_hello;
}

const ClientHelloInfo& TlsEngine::client_hello_info() const {
  impl_->ParseClientHello();
  return impl_->hello_info;
}

std::string TlsEngine::ja3() const {
  impl_->ParseClientHello();
  return impl_->ja3_cache;
}

}  // namespace net
