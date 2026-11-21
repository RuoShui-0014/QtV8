#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/config.h"

namespace net {

// ===========================================================================
// HTTP/2 指纹（Akamai 风格）
// ===========================================================================
//
// 指纹字段：
//   SETTINGS|WINDOW_UPDATE|PRIORITY|pseudo-header order
// 其中 SETTINGS 的**顺序**和值、连接级 WINDOW_UPDATE 增量、连接建立时发出
// 的 PRIORITY 帧序列、以及伪头顺序都是可被服务端识别的特征。
// ===========================================================================

struct H2PriorityFrame {
  uint32_t stream_id{0};   // PRIORITY 帧的流 id
  uint32_t dependency{0};  // 依赖的流 id
  uint8_t weight{0};       // 权重（线上编码为 weight-1）
  bool exclusive{false};
};

struct H2Fingerprint {
  std::string name;

  // 严格按顺序发送的 SETTINGS 项（id, value）。
  std::vector<std::pair<uint16_t, uint32_t>> settings;
  // 连接级 WINDOW_UPDATE 增量；0 表示不发送。
  uint32_t connection_window_update{0};
  // 目标浏览器在连接建立后发送的 PRIORITY 帧（Chrome 不发）。
  // 注意：nghttp2 1.70 起 PRIORITY 已按 RFC 9113 弃用（提交是 no-op），
  // 当前实现不会发送这些帧；保留字段用于描述与对比。
  std::vector<H2PriorityFrame> priorities;
  // 伪头顺序，元素为单个字母：m=:method a=:authority s=:scheme p=:path
  // （:protocol 固定随 :method 一起出现在最前，不在此列表）。
  std::vector<char> pseudo_header_order{'m', 'a', 's', 'p'};
  // 建议的常规请求头顺序（浏览器默认头）。
  std::vector<std::string> header_order;

  // 目标浏览器的 HEADERS 是否携带优先级信息（Chrome 会带）。
  // 注意：nghttp2 1.70 不再发送 HEADERS 优先级；Akamai 指纹第三段统计的是
  // 独立 PRIORITY 帧（Chrome 为 0），所以不影响指纹对齐。
  bool headers_with_priority{false};
  bool priority_exclusive{true};
  uint32_t priority_dependency{0};
  uint16_t priority_weight{256};  // RFC 7540 权重（线上编码为 weight-1）

  // Akamai 指纹字符串。
  [[nodiscard]] std::string ToAkamaiString() const;

  // SETTINGS 帧的负载（6 字节/项），用于 TLS ALPS 的 h2 应用设置。
  [[nodiscard]] std::string SerializeSettingsPayload() const;

  // SETTINGS 项查找；不存在返回 0。
  [[nodiscard]] uint32_t GetSetting(uint16_t id,
                                    uint32_t default_value = 0) const;
};

namespace h2_fingerprints {

const H2Fingerprint& Chrome();
const H2Fingerprint& Chrome120();
const H2Fingerprint& Firefox();
const H2Fingerprint& Safari();
// 大小写不敏感；支持 "chrome"/"chrome_131"/"firefox"/"safari"。
const H2Fingerprint* Find(std::string_view name);
const H2Fingerprint* FindById(int32_t id);
std::vector<std::string> Names();

}  // namespace h2_fingerprints

}  // namespace net
