#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/config.h"
#include "network/h2_fingerprint.h"
#include "network/tls_fingerprint.h"

namespace net {

struct Url;

// ===========================================================================
// 浏览器画像：TLS 指纹 + HTTP/2 指纹 + 默认请求头
// ===========================================================================
struct BrowserProfile {
  std::string name;
  const TlsFingerprint* tls{nullptr};
  const H2Fingerprint* h2{nullptr};
  std::string user_agent;
  // 默认请求头，顺序即发送顺序；值为空表示由 BuildBrowserHeaders 填充。
  std::vector<std::pair<std::string, std::string>> headers;
  // 保留字段以兼容旧代码；现在默认声明并与 Chrome 一致
  // （gzip, deflate, br, zstd，四种都能解码）。
  bool advertise_brotli_zstd{true};
};

namespace browser_profiles {

const BrowserProfile& Chrome();
const BrowserProfile& Chrome120();
const BrowserProfile& Firefox();
const BrowserProfile& Safari();
const BrowserProfile* Find(std::string_view name);
const BrowserProfile* FindById(int32_t id);
std::vector<std::string> Names();

}  // namespace browser_profiles

// 按画像补全默认请求头（顺序敏感）：
//   * 已存在的同名头（大小写不敏感）不覆盖；
//   * 自动补充 Host（HTTP/1.1）由调用方负责，这里只处理常规头；
//   * Accept-Encoding 按 profile.advertise_brotli_zstd 决定。
void BuildBrowserHeaders(
    const BrowserProfile& profile,
    const Url& url,
    std::vector<std::pair<std::string, std::string>>* headers);

}  // namespace net
