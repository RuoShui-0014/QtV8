#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/callback.h"

namespace net {

// 内置默认 User-Agent。HttpRequest::user_agent 为空时发送时使用，避免每个
// 请求对象构造时都分配一份长字符串。
inline constexpr std::string_view kDefaultUserAgent =
    "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
    "(KHTML, like Gecko) Chrome/125.0.0.0 Safari/537.36";

// ===========================================================================
// 回调类型别名 (XMLHttpRequest 风格)
// ===========================================================================
struct HttpResponse;  // 前置声明
struct ResponseStartInfo;

using ResponseCallback = base::Callback<void(const HttpResponse&)>;
// 可移动版本：同步 Execute 等场景直接把响应 move 出去，避免大 body 拷贝。
using OwnedResponseCallback = base::Callback<void(HttpResponse&&)>;
using DataCallback = base::Callback<void(const char* data, size_t size)>;
using VoidCallback = base::Callback<void()>;
using ErrorCallback = base::Callback<void(const std::string& error)>;

// 响应头就绪（首次收到响应头）时的信息：状态码 / 原因短语 / 实际 URL / 响应头。
// 回调只在调用期间有效，实现方需要自己拷贝需要的数据。
struct ResponseStartInfo {
  int32_t status_code{0};
  std::string status_text;
  std::string url;
  std::vector<std::pair<std::string, std::string>> headers;
};

using HeadersCallback = base::Callback<void(const ResponseStartInfo& info)>;

// ===========================================================================
// HTTP Method
// ===========================================================================
enum class HttpMethod : uint8_t {
  kGet = 0,
  kPost,
  kPut,
  kDelete,
  kPatch,
  kHead,
  kOptions,
  kConnect,
  kTrace
};

inline std::string_view HttpMethodToString(HttpMethod method) {
  switch (method) {
    case HttpMethod::kGet:
      return "GET";
    case HttpMethod::kPost:
      return "POST";
    case HttpMethod::kPut:
      return "PUT";
    case HttpMethod::kDelete:
      return "DELETE";
    case HttpMethod::kPatch:
      return "PATCH";
    case HttpMethod::kHead:
      return "HEAD";
    case HttpMethod::kOptions:
      return "OPTIONS";
    case HttpMethod::kConnect:
      return "CONNECT";
    case HttpMethod::kTrace:
      return "TRACE";
  }
  return "GET";
}

// ===========================================================================
// HTTP Headers（有序、允许重名；vector 存储避免每个头部一次节点分配）
// ===========================================================================
class HttpHeaders {
 public:
  using HeaderMap = std::vector<std::pair<std::string, std::string>>;

  void Add(std::string key, std::string value) {
    headers_.emplace_back(std::move(key), std::move(value));
  }

  void Set(std::string key, std::string value) {
    headers_.erase(
        std::remove_if(headers_.begin(), headers_.end(),
                       [&key](const auto& item) { return item.first == key; }),
        headers_.end());
    headers_.emplace_back(std::move(key), std::move(value));
  }

  [[nodiscard]] bool Has(std::string_view key) const {
    for (const auto& [name, value] : headers_) {
      if (name == key) {
        return true;
      }
    }
    return false;
  }

  [[nodiscard]] std::string_view Get(std::string_view key) const {
    for (const auto& [name, value] : headers_) {
      if (name == key) {
        return value;
      }
    }
    return {};
  }

  [[nodiscard]] size_t size() const { return headers_.size(); }
  [[nodiscard]] bool empty() const { return headers_.empty(); }
  void Clear() { headers_.clear(); }

  // 直接接管一个已经排好序/成形的头部列表（零拷贝）。
  static HttpHeaders FromVector(HeaderMap headers) {
    HttpHeaders result;
    result.headers_ = std::move(headers);
    return result;
  }

  [[nodiscard]] const HeaderMap& All() const { return headers_; }

  [[nodiscard]] std::string ToCurlString() const {
    std::string result;
    for (const auto& [k, v] : headers_) {
      result.append(k).append(": ").append(v).append("\r\n");
    }
    result.append("\r\n");
    return result;
  }

 private:
  HeaderMap headers_;
};

// ===========================================================================
// URL
// ===========================================================================
struct Url {
  std::string scheme;
  std::string host;
  uint16_t port{0};
  std::string path;
  std::string query;
  std::string fragment;
  std::string full;

  [[nodiscard]] std::string ToString() const { return full; }
};

// ===========================================================================
// HTTP Request
// ===========================================================================
struct HttpRequest {
  HttpMethod method{HttpMethod::kGet};
  // 自定义方法名：非空时优先于 method 枚举（XHR 允许任意合法的 method token，
  // 如 WebDAV 的 PROPFIND / REPORT）。
  std::string method_string;
  std::string url;
  HttpHeaders headers;
  // 有序请求头：NetworkService 会先按此顺序输出，再补 headers 中未出现的项
  // （浏览器指纹需要精确的头部顺序）。
  std::vector<std::pair<std::string, std::string>> ordered_headers;
  std::string body;
  int32_t timeout_ms{30000};  // 超时(毫秒)
  bool follow_redirects{true};
  int32_t max_redirects{10};
  bool verify_ssl{false};  // 默认关闭 (如需验证请设置 CA 包路径)
  std::string ca_file;     // 自定义 CA（verify_ssl 时使用）
  std::string ca_path;
  // 代理：http://[user:pass@]host:port 或 socks5://[user:pass@]host:port。
  // 空表示直连；https 代理暂不支持。
  std::string proxy;
  // 自定义 UA；为空时发送内置默认 UA（send_default_user_agent=false 可完全不发）。
  std::string user_agent;
  bool send_default_user_agent{true};

  // TLS 指纹配置
  int32_t tls_fingerprint_id{0};  // 0=默认, 1=Chrome, 2=Firefox, 3=Safari

  // HTTP 版本: 0=默认, 1=HTTP/1.1, 2=HTTP/2, 3=HTTP/3（QUIC，仅 https）
  int32_t http_version{2};
  // 为 true 时优先使用 HTTP/3（等价于 http_version=3，但 0/2 时也可显式开启）。
  bool enable_http3{false};
  // TCP FastOpen (需要系统支持)
  bool tcp_fast_open{true};

  // ==================================================================
  // NetworkService（libuv + BoringSSL）使用的浏览器模拟选项
  // ==================================================================
  // 浏览器画像名称（"chrome"/"chrome_120"/"firefox"/"safari"）。非空时
  // 自动套用对应的 TLS + HTTP/2 指纹与默认请求头。
  std::string browser_profile;
  // 单独覆盖 TLS 指纹名称；为空时随 browser_profile。
  std::string tls_profile;
  // 是否允许 HTTP/2（https 且服务端 ALPN 选择 h2 时生效）。
  bool enable_http2{true};
  // 是否解码 gzip/deflate 响应体。
  bool decompress{true};
  // 只关心状态码/头部时丢弃响应体：不缓冲、不复制；若同时设置了
  // onprogress，则仍然流式回调但不落进 response.body。
  bool discard_body{false};
  // 允许 TLS 会话恢复（TLS 1.2 session id / TLS 1.3 ticket）。默认开启。
  bool enable_tls_session_cache{true};
  // QUIC 握手完成后主动切换本地 UDP 端口（NAT rebinding 场景的连接迁移）。
  bool enable_quic_migration{false};
  // 是否自动填充浏览器默认请求头（默认在 browser_profile 非空时开启）。
  bool browser_headers{true};

  // ==================================================================
  // XHR 风格回调 — 直接在 HttpRequest 上设置
  //
  // 生命周期:
  //   onloadstart → (onprogress*) → onload | onerror | ontimeout | onabort
  //                                                                  ↓
  //                                                           onloadend
  //                                                           (always)
  // ==================================================================
  HeadersCallback
      onloadstart;          // 首次收到响应头时（状态码 / 原因短语 / 响应头）
  DataCallback onprogress;  // 每块数据到达时 (data, size)
  ResponseCallback onload;  // 请求成功完成
  OwnedResponseCallback onload_owned;  // 请求成功完成（响应可 move，优先于 onload）
  ErrorCallback onerror;    // 网络错误
  VoidCallback ontimeout;   // 超时
  VoidCallback onabort;     // 被取消
  VoidCallback onloadend;   // 请求结束 (无论成功/失败)
};

// ===========================================================================
// HTTP Response
// ===========================================================================
struct HttpResponse {
  int32_t status_code{0};
  std::string status_text;
  HttpHeaders headers;
  std::string body;
  double total_time_ms{0.0};
  double namelookup_time_ms{0.0};
  double connect_time_ms{0.0};
  double tls_time_ms{0.0};
  std::string effective_url;
  bool success{false};
  std::string error_message;

  // NetworkService 附加的诊断信息。
  std::string protocol;        // "h2" / "http/1.1"
  std::string alpn;            // 协商出的 ALPN
  std::string tls_ja3;         // 实际 ClientHello 的 JA3
  std::string h2_fingerprint;  // 期望的 Akamai 指纹
  int32_t redirect_count{0};
  bool was_compressed{false};

  [[nodiscard]] bool Ok() const {
    return status_code >= 200 && status_code < 300;
  }
};

// ===========================================================================
// JA3 TLS 指纹
// ===========================================================================
struct JA3Fingerprint {
  std::string name;        // 浏览器名称
  int32_t tls_version{0};  // TLS 版本
  std::vector<uint16_t> cipher_suites;
  std::vector<uint16_t> extensions;
  std::vector<uint16_t> supported_groups;
  std::vector<uint8_t> ec_point_formats;

  [[nodiscard]] std::string ToJA3String() const;
};

// ===========================================================================
// 预定义的浏览器 TLS 指纹
// ===========================================================================
namespace browser_fingerprints {

// Chrome 125 (Windows)
inline const JA3Fingerprint& Chrome() {
  static const JA3Fingerprint fp{
      .name = "Chrome 125",
      .tls_version = 772,  // TLS 1.2
      .cipher_suites = {0x1301, 0x1302, 0x1303, 0xc02b, 0xc02f, 0xc02c, 0xc030,
                        0xcca9, 0xcca8, 0xc013, 0xc014, 0x009c, 0x009d, 0x002f,
                        0x0035, 0x000a, 0x009e, 0x009f},
      .extensions = {0x0000, 0x0001, 0x000b, 0x000d, 0x0010, 0x0012,
                     0x0013, 0x0015, 0x0016, 0x0017, 0x002b, 0x002d,
                     0x0033, 0x4469, 0xff01, 0x0005, 0x000a, 0x0018,
                     0x001b, 0x0023, 0x3374, 0xfcb9},
      .supported_groups = {0x001d, 0x0017, 0x001e, 0x0019, 0x0018},
      .ec_point_formats = {0x00}};
  return fp;
}

// Firefox 126 (Windows)
inline const JA3Fingerprint& Firefox() {
  static const JA3Fingerprint fp{
      .name = "Firefox 126",
      .tls_version = 772,
      .cipher_suites = {0x1301, 0x1302, 0x1303, 0xc02b, 0xc02f, 0xc02c, 0xc030,
                        0xcca9, 0xcca8, 0xc013, 0xc014, 0x009c, 0x009d, 0x002f,
                        0x0035},
      .extensions = {0x0000, 0x0001, 0x000b, 0x000d, 0x0010, 0x0012, 0x0013,
                     0x0015, 0x0016, 0x0017, 0x002b, 0x002d, 0x0033, 0x4469,
                     0xff01, 0x0005, 0x000a, 0x0018, 0x001b, 0x0023, 0x3374},
      .supported_groups = {0x001d, 0x0017, 0x001e, 0x0019, 0x0018},
      .ec_point_formats = {0x00}};
  return fp;
}

// Safari 17 (macOS)
inline const JA3Fingerprint& Safari() {
  static const JA3Fingerprint fp{
      .name = "Safari 17",
      .tls_version = 772,
      .cipher_suites = {0x1301, 0x1302, 0x1303, 0xc02b, 0xc02f, 0xc02c, 0xc030,
                        0xc009, 0xc00a, 0xc013, 0xc014, 0x009c, 0x009d, 0x002f,
                        0x0035, 0x000a},
      .extensions = {0x0000, 0x000b, 0x000d, 0x0010, 0x0012, 0x0013, 0x0015,
                     0x0016, 0x0017, 0x002b, 0x002d, 0x0033, 0x4469, 0xff01,
                     0x0005, 0x000a, 0x0018, 0x001b},
      .supported_groups = {0x001d, 0x0017, 0x001e, 0x0019, 0x0018},
      .ec_point_formats = {0x00}};
  return fp;
}

// 根据 ID 获取指纹
inline const JA3Fingerprint& GetById(int32_t id) {
  switch (id) {
    case 1:
      return Chrome();
    case 2:
      return Firefox();
    case 3:
      return Safari();
    default:
      return Chrome();
  }
}

}  // namespace browser_fingerprints

// ===========================================================================
// URL 解析工具
// ===========================================================================
namespace url_utils {

Url Parse(std::string_view url);

}  // namespace url_utils

}  // namespace net
