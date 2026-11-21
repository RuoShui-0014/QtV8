#include "network/h2_fingerprint.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <string>

namespace net {
namespace {

// HTTP/2 SETTINGS 参数名（用于生成 Akamai 指纹与兼容性判断）。
constexpr uint16_t kSettingsHeaderTableSize = 1;
constexpr uint16_t kSettingsEnablePush = 2;
constexpr uint16_t kSettingsMaxConcurrentStreams = 3;
constexpr uint16_t kSettingsInitialWindowSize = 4;
constexpr uint16_t kSettingsMaxFrameSize = 5;
constexpr uint16_t kSettingsMaxHeaderListSize = 6;
constexpr uint16_t kSettingsNoRfc7540Priorities = 9;

std::string LowerAscii(std::string_view text) {
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(), [](char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  });
  return result;
}

}  // namespace

std::string H2Fingerprint::ToAkamaiString() const {
  std::string result;
  for (size_t i = 0; i < settings.size(); ++i) {
    if (i != 0) {
      result.push_back(';');
    }
    result += std::to_string(settings[i].first);
    result.push_back(':');
    result += std::to_string(settings[i].second);
  }
  result.push_back('|');
  result += std::to_string(connection_window_update);
  result.push_back('|');
  if (priorities.empty()) {
    result.push_back('0');
  } else {
    for (size_t i = 0; i < priorities.size(); ++i) {
      if (i != 0) {
        result.push_back(',');
      }
      const H2PriorityFrame& frame = priorities[i];
      result += std::to_string(frame.stream_id);
      result.push_back(':');
      result.push_back(frame.exclusive ? '1' : '0');
      result.push_back(':');
      result += std::to_string(frame.dependency);
      result.push_back(':');
      result += std::to_string(frame.weight);
    }
  }
  result.push_back('|');
  for (size_t i = 0; i < pseudo_header_order.size(); ++i) {
    if (i != 0) {
      result.push_back(',');
    }
    result.push_back(pseudo_header_order[i]);
  }
  return result;
}

std::string H2Fingerprint::SerializeSettingsPayload() const {
  std::string payload;
  payload.reserve(settings.size() * 6);
  for (const auto& [id, value] : settings) {
    payload.push_back(static_cast<char>((id >> 8) & 0xff));
    payload.push_back(static_cast<char>(id & 0xff));
    payload.push_back(static_cast<char>((value >> 24) & 0xff));
    payload.push_back(static_cast<char>((value >> 16) & 0xff));
    payload.push_back(static_cast<char>((value >> 8) & 0xff));
    payload.push_back(static_cast<char>(value & 0xff));
  }
  return payload;
}

uint32_t H2Fingerprint::GetSetting(uint16_t id, uint32_t default_value) const {
  for (const auto& [key, value] : settings) {
    if (key == id) {
      return value;
    }
  }
  return default_value;
}

namespace h2_fingerprints {
namespace {

std::vector<std::string> ChromeHeaderOrder() {
  return {
      "sec-ch-ua",          "sec-ch-ua-mobile",
      "sec-ch-ua-platform", "upgrade-insecure-requests",
      "user-agent",         "accept",
      "sec-fetch-site",     "sec-fetch-mode",
      "sec-fetch-user",     "sec-fetch-dest",
      "accept-encoding",    "accept-language",
      "priority",
  };
}

H2Fingerprint MakeChrome(bool include_rfc7540_priority_setting) {
  H2Fingerprint fp;
  fp.name = "chrome";
  // Chromium 的 SETTINGS 是 std::map，按 id 升序序列化：1,2,4,6。
  // 注意：Chrome 不发送 id 3（MAX_CONCURRENT_STREAMS）。
  fp.settings.emplace_back(kSettingsHeaderTableSize, 65536);
  fp.settings.emplace_back(kSettingsEnablePush, 0);
  fp.settings.emplace_back(kSettingsInitialWindowSize, 6291456);
  fp.settings.emplace_back(kSettingsMaxHeaderListSize, 262144);
  if (include_rfc7540_priority_setting) {
    fp.settings.emplace_back(kSettingsNoRfc7540Priorities, 1);
  }
  fp.connection_window_update = 15663105;  // 15 MB - 65535
  fp.pseudo_header_order = {'m', 'a', 's', 'p'};
  fp.header_order = ChromeHeaderOrder();
  // Chrome 的 HEADERS 帧带 PRIORITY：exclusive, dep=0, weight=256。
  fp.headers_with_priority = true;
  fp.priority_exclusive = true;
  fp.priority_dependency = 0;
  fp.priority_weight = 256;
  return fp;
}

}  // namespace

const H2Fingerprint& Chrome() {
  static const H2Fingerprint fp = MakeChrome(false);
  return fp;
}

// Chrome 120 与 131 的 h2 指纹一致；保留独立入口便于以后按版本调整。
const H2Fingerprint& Chrome120() {
  static const H2Fingerprint fp = MakeChrome(false);
  return fp;
}

const H2Fingerprint& Firefox() {
  static const H2Fingerprint fp = [] {
    H2Fingerprint out;
    out.name = "firefox";
    out.settings.emplace_back(kSettingsHeaderTableSize, 65536);
    out.settings.emplace_back(kSettingsEnablePush, 0);
    out.settings.emplace_back(kSettingsInitialWindowSize, 131072);
    out.settings.emplace_back(kSettingsMaxFrameSize, 16384);
    out.connection_window_update = 12517377;  // 12 MB - 65535
    out.pseudo_header_order = {'m', 'p', 'a', 's'};
    out.header_order = {"user-agent",      "accept",         "accept-language",
                        "accept-encoding", "sec-fetch-dest", "sec-fetch-mode",
                        "sec-fetch-site",  "priority"};
    return out;
  }();
  return fp;
}

const H2Fingerprint& Safari() {
  static const H2Fingerprint fp = [] {
    H2Fingerprint out;
    out.name = "safari";
    out.settings.emplace_back(kSettingsMaxConcurrentStreams, 100);
    out.settings.emplace_back(kSettingsInitialWindowSize, 4194304);
    out.connection_window_update = 10420225;  // 10 MB - 65535
    out.pseudo_header_order = {'m', 's', 'p', 'a'};
    out.header_order = {"accept",     "sec-fetch-site",  "sec-fetch-dest",
                        "user-agent", "accept-language", "accept-encoding",
                        "priority"};
    return out;
  }();
  return fp;
}

const H2Fingerprint* Find(std::string_view name) {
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

const H2Fingerprint* FindById(int32_t id) {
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

}  // namespace h2_fingerprints

}  // namespace net
