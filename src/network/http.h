#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback.h"
#include "base/config.h"

namespace net {

// ===========================================================================
// 回调类型别名 (XMLHttpRequest 风格)
// ===========================================================================
struct HttpResponse;  // 前置声明

using ResponseCallback = base::Callback<void(const HttpResponse&)>;
using DataCallback = base::Callback<void(const char* data, size_t size)>;
using VoidCallback = base::Callback<void()>;
using ErrorCallback = base::Callback<void(const std::string& error)>;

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
// HTTP Headers (multimap)
// ===========================================================================
class HttpHeaders {
 public:
  using HeaderMap = std::multimap<std::string, std::string, std::less<>>;

  void Add(std::string key, std::string value) {
    headers_.emplace(std::move(key), std::move(value));
  }

  void Set(std::string key, std::string value) {
    headers_.erase(key);
    headers_.emplace(std::move(key), std::move(value));
  }

  [[nodiscard]] bool Has(std::string_view key) const {
    return headers_.find(key) != headers_.end();
  }

  [[nodiscard]] std::string_view Get(std::string_view key) const {
    auto it = headers_.find(key);
    if (it != headers_.end()) {
      return it->second;
    }
    return {};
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
  std::string url;
  HttpHeaders headers;
  std::string body;
  int32_t timeout_ms{30000};  // 超时(毫秒)
  bool follow_redirects{true};
  int32_t max_redirects{10};
  bool verify_ssl{false};  // 默认关闭 (如需验证请设置 CA 包路径)
  std::string proxy;
  std::string user_agent{
      "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
      "(KHTML, like Gecko) Chrome/125.0.0.0 Safari/537.36"};

  // TLS 指纹配置
  int32_t tls_fingerprint_id{0};  // 0=默认, 1=Chrome, 2=Firefox, 3=Safari

  // HTTP 版本: 0=默认(curl决定), 1=HTTP/1.1, 2=HTTP/2
  int32_t http_version{2};
  // TCP FastOpen (需要系统支持)
  bool tcp_fast_open{true};

  // ==================================================================
  // XHR 风格回调 — 直接在 HttpRequest 上设置
  //
  // 生命周期:
  //   onloadstart → (onprogress*) → onload | onerror | ontimeout | onabort
  //                                                                  ↓
  //                                                           onloadend
  //                                                           (always)
  // ==================================================================
  VoidCallback onloadstart;  // 首次收到响应头时
  DataCallback onprogress;   // 每块数据到达时 (data, size)
  ResponseCallback onload;   // 请求成功完成
  ErrorCallback onerror;     // 网络错误
  VoidCallback ontimeout;    // 超时
  VoidCallback onabort;      // 被取消
  VoidCallback onloadend;    // 请求结束 (无论成功/失败)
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
