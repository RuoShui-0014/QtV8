#pragma once

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <string>
#include <string_view>

#include "base/config.h"

namespace net {

// ===========================================================================
// 代理配置
// ===========================================================================
//
// 支持：
//   * http://[user:pass@]host[:port]     HTTP 代理（https 目标走 CONNECT 隧道）
//   * socks5://[user:pass@]host[:port]   SOCKS5（域名/ IPv4 / IPv6）
//   * socks5h://...                      同 socks5（目标域名交给代理解析）
// 不支持 https:// 代理（TLS-in-TLS），解析时会明确报错。
//
// 无 scheme 时按 http:// 处理（如 "127.0.0.1:8080"）。
// ===========================================================================
struct ProxyConfig {
  enum class Type : uint8_t { kNone = 0, kHttp, kSocks5 };

  Type type{Type::kNone};
  std::string host;
  uint16_t port{0};
  std::string username;
  std::string password;

  [[nodiscard]] bool enabled() const { return type != Type::kNone; }

  // 连接池 key 用（不含密码）。
  [[nodiscard]] std::string ToKey() const {
    switch (type) {
      case Type::kHttp:
        break;
      case Type::kSocks5:
        break;
      case Type::kNone:
        return "direct";
    }
    std::string key = type == Type::kHttp ? "http://" : "socks5://";
    key += host;
    key += ':';
    key += std::to_string(port);
    if (!username.empty()) {
      key += "|u=";
      key += username;
    }
    return key;
  }
};

namespace proxy_detail {

inline std::string Trim(std::string_view text) {
  size_t begin = 0;
  size_t end = text.size();
  while (begin < end && std::isspace(static_cast<unsigned char>(text[begin]))) {
    ++begin;
  }
  while (end > begin &&
         std::isspace(static_cast<unsigned char>(text[end - 1]))) {
    --end;
  }
  return std::string(text.substr(begin, end - begin));
}

inline std::string LowerAscii(std::string_view text) {
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(), [](char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  });
  return result;
}

inline std::string PercentDecode(std::string_view text) {
  std::string result;
  result.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    if (text[i] == '%' && i + 2 < text.size()) {
      const auto hex = [](char c) -> int {
        if (c >= '0' && c <= '9') {
          return c - '0';
        }
        if (c >= 'a' && c <= 'f') {
          return c - 'a' + 10;
        }
        if (c >= 'A' && c <= 'F') {
          return c - 'A' + 10;
        }
        return -1;
      };
      const int hi = hex(text[i + 1]);
      const int lo = hex(text[i + 2]);
      if (hi >= 0 && lo >= 0) {
        result.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
        continue;
      }
    }
    result.push_back(text[i]);
  }
  return result;
}

inline bool ParsePort(std::string_view text, uint16_t* port) {
  if (text.empty()) {
    return false;
  }
  uint32_t value = 0;
  for (char c : text) {
    if (c < '0' || c > '9') {
      return false;
    }
    value = value * 10 + static_cast<uint32_t>(c - '0');
    if (value > 65535) {
      return false;
    }
  }
  if (value == 0) {
    return false;
  }
  *port = static_cast<uint16_t>(value);
  return true;
}

}  // namespace proxy_detail

// 解析代理字符串；失败时返回 false 并写入 error（中文，可直接展示）。
inline bool ParseProxy(std::string_view text,
                       ProxyConfig* config,
                       std::string* error) {
  ProxyConfig result;
  const std::string trimmed = proxy_detail::Trim(text);
  if (trimmed.empty()) {
    *config = result;
    return true;
  }

  std::string rest = trimmed;
  const size_t scheme_end = rest.find("://");
  std::string scheme = "http";
  if (scheme_end != std::string::npos) {
    scheme = proxy_detail::LowerAscii(rest.substr(0, scheme_end));
    rest = rest.substr(scheme_end + 3);
  }

  if (scheme == "http" || scheme == "https") {
    if (scheme == "https") {
      if (error != nullptr) {
        *error = "暂不支持 https:// 代理（需要 TLS-in-TLS）";
      }
      return false;
    }
    result.type = ProxyConfig::Type::kHttp;
  } else if (scheme == "socks5" || scheme == "socks5h") {
    result.type = ProxyConfig::Type::kSocks5;
  } else {
    if (error != nullptr) {
      *error = "不支持的代理协议: " + scheme;
    }
    return false;
  }

  if (rest.empty()) {
    if (error != nullptr) {
      *error = "代理地址为空";
    }
    return false;
  }

  // userinfo@host:port（密码里允许 @，按最后一个 @ 切分）。
  const size_t at = rest.rfind('@');
  if (at != std::string::npos) {
    const std::string userinfo = rest.substr(0, at);
    rest = rest.substr(at + 1);
    const size_t colon = userinfo.find(':');
    if (colon == std::string::npos) {
      result.username = proxy_detail::PercentDecode(userinfo);
    } else {
      result.username = proxy_detail::PercentDecode(userinfo.substr(0, colon));
      result.password = proxy_detail::PercentDecode(userinfo.substr(colon + 1));
    }
  }

  if (rest.empty()) {
    if (error != nullptr) {
      *error = "代理地址缺少主机名";
    }
    return false;
  }

  std::string port_text;
  if (rest.front() == '[') {
    const size_t close = rest.find(']');
    if (close == std::string::npos) {
      if (error != nullptr) {
        *error = "代理 IPv6 地址缺少 ']'";
      }
      return false;
    }
    result.host = rest.substr(1, close - 1);
    if (close + 1 < rest.size()) {
      if (rest[close + 1] != ':') {
        if (error != nullptr) {
          *error = "代理地址格式非法";
        }
        return false;
      }
      port_text = rest.substr(close + 2);
    }
  } else {
    const size_t colon = rest.rfind(':');
    // 只接受一个冒号（IPv6 必须加方括号）。
    if (colon != std::string::npos) {
      if (rest.find(':') != colon) {
        if (error != nullptr) {
          *error = "代理 IPv6 地址需要方括号";
        }
        return false;
      }
      result.host = rest.substr(0, colon);
      port_text = rest.substr(colon + 1);
    } else {
      result.host = rest;
    }
  }

  if (result.host.empty()) {
    if (error != nullptr) {
      *error = "代理地址缺少主机名";
    }
    return false;
  }
  if (!port_text.empty()) {
    if (!proxy_detail::ParsePort(port_text, &result.port)) {
      if (error != nullptr) {
        *error = "代理端口非法";
      }
      return false;
    }
  } else {
    result.port = result.type == ProxyConfig::Type::kHttp ? 80 : 1080;
  }
  *config = std::move(result);
  return true;
}

// Basic 认证头（"Basic base64(user:pass)"）。
inline std::string BasicProxyAuthorization(std::string_view username,
                                           std::string_view password) {
  static const char kBase64Table[] =
      "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const std::string raw = std::string(username) + ":" + std::string(password);
  std::string encoded;
  encoded.reserve(((raw.size() + 2) / 3) * 4);
  size_t i = 0;
  while (i + 2 < raw.size()) {
    const uint32_t value = (static_cast<uint8_t>(raw[i]) << 16) |
                           (static_cast<uint8_t>(raw[i + 1]) << 8) |
                           static_cast<uint8_t>(raw[i + 2]);
    encoded.push_back(kBase64Table[(value >> 18) & 0x3f]);
    encoded.push_back(kBase64Table[(value >> 12) & 0x3f]);
    encoded.push_back(kBase64Table[(value >> 6) & 0x3f]);
    encoded.push_back(kBase64Table[value & 0x3f]);
    i += 3;
  }
  if (i < raw.size()) {
    uint32_t value = static_cast<uint8_t>(raw[i]) << 16;
    if (i + 1 < raw.size()) {
      value |= static_cast<uint8_t>(raw[i + 1]) << 8;
    }
    encoded.push_back(kBase64Table[(value >> 18) & 0x3f]);
    encoded.push_back(kBase64Table[(value >> 12) & 0x3f]);
    encoded.push_back(i + 1 < raw.size() ? kBase64Table[(value >> 6) & 0x3f]
                                         : '=');
    encoded.push_back('=');
  }
  return "Basic " + encoded;
}

}  // namespace net
