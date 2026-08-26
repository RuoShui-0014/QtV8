#include "network/http.h"

#include <cstdio>
#include <string>

namespace net {

std::string_view HttpMethodToString(HttpMethod method) {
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

HttpMethod StringToHttpMethod(std::string_view method) {
  net::HttpMethod met{net::HttpMethod::kGet};
  if (method == "GET") {
    met = net::HttpMethod::kGet;
  } else if (method == "POST") {
    met = net::HttpMethod::kPost;
  } else if (method == "PUT") {
    met = net::HttpMethod::kPut;
  } else if (method == "DELETE") {
    met = net::HttpMethod::kDelete;
  } else if (method == "PATCH") {
    met = net::HttpMethod::kPatch;
  } else if (method == "HEAD") {
    met = net::HttpMethod::kHead;
  } else if (method == "OPTIONS") {
    met = net::HttpMethod::kOptions;
  } else if (method == "CONNECT") {
    met = net::HttpMethod::kConnect;
  } else if (method == "TRACE") {
    met = net::HttpMethod::kTrace;
  }
  return met;
}

// ===========================================================================
// JA3 字符串生成
// ===========================================================================
std::string JA3Fingerprint::ToJA3String() const {
  std::string result;

  // TLS 版本
  result += std::to_string(tls_version);
  result += ",";

  // 密码套件
  for (size_t i = 0; i < cipher_suites.size(); ++i) {
    if (i > 0) {
      result += "-";
    }
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02x%02x", (cipher_suites[i] >> 8) & 0xff,
                  cipher_suites[i] & 0xff);
    result += buf;
  }
  result += ",";

  // 扩展
  for (size_t i = 0; i < extensions.size(); ++i) {
    if (i > 0) {
      result += "-";
    }
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02x%02x", (extensions[i] >> 8) & 0xff,
                  extensions[i] & 0xff);
    result += buf;
  }
  result += ",";

  // 支持的曲线组
  for (size_t i = 0; i < supported_groups.size(); ++i) {
    if (i > 0) {
      result += "-";
    }
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02x%02x",
                  (supported_groups[i] >> 8) & 0xff,
                  supported_groups[i] & 0xff);
    result += buf;
  }
  result += ",";

  // EC 点格式
  for (size_t i = 0; i < ec_point_formats.size(); ++i) {
    if (i > 0) {
      result += "-";
    }
    char buf[8];
    std::snprintf(buf, sizeof(buf), "%02x", ec_point_formats[i]);
    result += buf;
  }

  return result;
}

// ===========================================================================
// URL 解析实现
// ===========================================================================
namespace url_utils {

Url Parse(std::string_view url_str) {
  Url url;
  url.full = url_str;

  // 查找协议分隔符
  auto scheme_end = url_str.find("://");
  if (scheme_end != std::string_view::npos) {
    url.scheme = url_str.substr(0, scheme_end);
    url_str.remove_prefix(scheme_end + 3);
  }

  // 查找路径开始
  auto path_start = url_str.find('/');
  auto query_start = url_str.find('?');
  auto fragment_start = url_str.find('#');

  // 确定 host 部分结束位置
  auto host_end = path_start;
  if (query_start != std::string_view::npos && query_start < host_end) {
    host_end = query_start;
  }
  if (fragment_start != std::string_view::npos && fragment_start < host_end) {
    host_end = fragment_start;
  }

  std::string_view host_part;
  if (host_end != std::string_view::npos) {
    host_part = url_str.substr(0, host_end);
  } else {
    host_part = url_str;
  }

  // 解析 host 和 port
  auto colon_pos = host_part.rfind(':');
  if (colon_pos != std::string_view::npos) {
    url.host = host_part.substr(0, colon_pos);
    auto port_str = host_part.substr(colon_pos + 1);
    if (!port_str.empty()) {
      url.port = static_cast<uint16_t>(std::stoi(std::string(port_str)));
    }
  } else {
    url.host = host_part;
  }

  // 默认端口
  if (url.port == 0) {
    if (url.scheme == "https") {
      url.port = 443;
    } else if (url.scheme == "http") {
      url.port = 80;
    }
  }

  // 路径
  auto after_host = url_str.substr(host_part.size());
  if (!after_host.empty()) {
    // 查找路径 (直到 ? 或 #)
    auto end_of_path = after_host.find('?');
    auto end_of_path2 = after_host.find('#');
    if (end_of_path2 != std::string_view::npos && end_of_path2 < end_of_path) {
      end_of_path = end_of_path2;
    }

    if (end_of_path != std::string_view::npos) {
      url.path = after_host.substr(0, end_of_path);
    } else {
      url.path = after_host;
    }

    // 查询参数
    if (query_start != std::string_view::npos) {
      auto q_end = fragment_start;
      if (q_end != std::string_view::npos) {
        url.query = url_str.substr(query_start + 1, q_end - query_start - 1);
      } else {
        url.query = url_str.substr(query_start + 1);
      }
    }

    // 片段
    if (fragment_start != std::string_view::npos) {
      url.fragment = url_str.substr(fragment_start + 1);
    }
  } else {
    url.path = "/";
  }

  return url;
}

}  // namespace url_utils
}  // namespace net
