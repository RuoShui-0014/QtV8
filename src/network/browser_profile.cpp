#include "network/browser_profile.h"

#include <algorithm>
#include <cctype>
#include <string>

#include "network/http.h"

namespace net {
namespace {

std::string LowerAscii(std::string_view text) {
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(), [](char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  });
  return result;
}

bool IEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

bool HasHeader(const std::vector<std::pair<std::string, std::string>>& headers,
               std::string_view name) {
  for (const auto& [key, value] : headers) {
    if (IEquals(key, name)) {
      return true;
    }
  }
  return false;
}

std::vector<std::pair<std::string, std::string>> ChromeHeaders() {
  return {
      {"sec-ch-ua",
       "\"Google Chrome\";v=\"131\", \"Chromium\";v=\"131\", "
       "\"Not_A Brand\";v=\"24\""},
      {"sec-ch-ua-mobile", "?0"},
      {"sec-ch-ua-platform", "\"Windows\""},
      {"upgrade-insecure-requests", "1"},
      {"user-agent", ""},
      {"accept",
       "text/html,application/xhtml+xml,application/xml;q=0.9,"
       "image/avif,image/webp,image/apng,*/*;q=0.8,"
       "application/signed-exchange;v=b3;q=0.7"},
      {"sec-fetch-site", "none"},
      {"sec-fetch-mode", "navigate"},
      {"sec-fetch-user", "?1"},
      {"sec-fetch-dest", "document"},
      {"accept-encoding", ""},
      {"accept-language", "en-US,en;q=0.9"},
      {"priority", "u=0, i"},
  };
}

std::vector<std::pair<std::string, std::string>> FirefoxHeaders() {
  return {
      {"user-agent", ""},
      {"accept",
       "text/html,application/xhtml+xml,application/xml;q=0.9,"
       "image/avif,image/webp,image/png,image/svg+xml,*/*;q=0.8"},
      {"accept-language", "en-US,en;q=0.5"},
      {"accept-encoding", ""},
      {"sec-fetch-dest", "document"},
      {"sec-fetch-mode", "navigate"},
      {"sec-fetch-site", "none"},
      {"sec-fetch-user", "?1"},
      {"upgrade-insecure-requests", "1"},
      {"priority", "u=0, i"},
      {"te", "trailers"},
  };
}

std::vector<std::pair<std::string, std::string>> SafariHeaders() {
  return {
      {"accept",
       "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8"},
      {"sec-fetch-site", "none"},
      {"sec-fetch-dest", "document"},
      {"user-agent", ""},
      {"accept-language", "en-US,en;q=0.9"},
      {"accept-encoding", ""},
      {"priority", "u=0, i"},
  };
}

}  // namespace

namespace browser_profiles {

const BrowserProfile& Chrome() {
  static const BrowserProfile profile = [] {
    BrowserProfile out;
    out.name = "chrome_131";
    out.tls = &tls_fingerprints::Chrome();
    out.h2 = &h2_fingerprints::Chrome();
    out.user_agent =
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
    out.headers = ChromeHeaders();
    return out;
  }();
  return profile;
}

const BrowserProfile& Chrome120() {
  static const BrowserProfile profile = [] {
    BrowserProfile out = Chrome();
    out.name = "chrome_120";
    out.tls = &tls_fingerprints::Chrome120();
    out.h2 = &h2_fingerprints::Chrome120();
    out.user_agent =
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
        "(KHTML, like Gecko) Chrome/120.0.0.0 Safari/537.36";
    out.headers[0].second =
        "\"Not_A Brand\";v=\"8\", \"Chromium\";v=\"120\", "
        "\"Google Chrome\";v=\"120\"";
    return out;
  }();
  return profile;
}

const BrowserProfile& Firefox() {
  static const BrowserProfile profile = [] {
    BrowserProfile out;
    out.name = "firefox_128";
    out.tls = &tls_fingerprints::Firefox();
    out.h2 = &h2_fingerprints::Firefox();
    out.user_agent =
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64; rv:128.0) "
        "Gecko/20100101 Firefox/128.0";
    out.headers = FirefoxHeaders();
    return out;
  }();
  return profile;
}

const BrowserProfile& Safari() {
  static const BrowserProfile profile = [] {
    BrowserProfile out;
    out.name = "safari_18";
    out.tls = &tls_fingerprints::Safari();
    out.h2 = &h2_fingerprints::Safari();
    out.user_agent =
        "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
        "AppleWebKit/605.1.15 (KHTML, like Gecko) Version/18.0 Safari/605.1.15";
    out.headers = SafariHeaders();
    return out;
  }();
  return profile;
}

const BrowserProfile* Find(std::string_view name) {
  const std::string lower = LowerAscii(name);
  if (lower.empty()) {
    return nullptr;
  }
  if (lower == "chrome" || lower == "chrome_131" || lower == "chrome131" ||
      lower == "chrome_133" || lower == "chrome_144") {
    return &Chrome();
  }
  if (lower == "chrome_120" || lower == "chrome120") {
    return &Chrome120();
  }
  if (lower == "firefox" || lower == "firefox_128" || lower == "firefox128") {
    return &Firefox();
  }
  if (lower == "safari" || lower == "safari_18" || lower == "safari18") {
    return &Safari();
  }
  return nullptr;
}

const BrowserProfile* FindById(int32_t id) {
  switch (id) {
    case 1:
      return &Chrome();
    case 2:
      return &Firefox();
    case 3:
      return &Safari();
    case 4:
      return &Chrome120();
    default:
      return nullptr;
  }
}

std::vector<std::string> Names() {
  return {"chrome", "chrome_120", "firefox", "safari"};
}

}  // namespace browser_profiles

void BuildBrowserHeaders(
    const BrowserProfile& profile,
    const Url& url,
    std::vector<std::pair<std::string, std::string>>* headers) {
  const bool https = url.scheme == "https";
  for (const auto& [key, value] : profile.headers) {
    if (HasHeader(*headers, key)) {
      continue;
    }
    std::string resolved = value;
    if (key == "user-agent") {
      resolved = profile.user_agent;
    } else if (key == "accept-encoding") {
      // 与 Chrome 一致；客户端能解压 gzip/deflate/br/zstd 四种编码。
      resolved = "gzip, deflate, br, zstd";
    } else if (key == "upgrade-insecure-requests" && !https) {
      continue;
    }
    headers->emplace_back(key, std::move(resolved));
  }
  // Origin / Referer 留给调用方按需补充。
}

}  // namespace net
