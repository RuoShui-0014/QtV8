#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

#include "base/config.h"

// 前置声明 BoringSSL 类型（避免在头文件里引入 openssl 头）。
typedef struct ssl_ctx_st SSL_CTX;
typedef struct ssl_st SSL;

namespace net {

// ===========================================================================
// ClientHello 解析结果（用于计算实际发出的 JA3 指纹）
// ===========================================================================
struct ClientHelloInfo {
  uint16_t legacy_version{0};           // 通常是 0x0303 (771)
  std::vector<uint16_t> cipher_suites;  // 含 GREASE
  std::vector<uint16_t> extensions;     // 扩展类型，按线上顺序
  std::vector<uint16_t> supported_groups;
  std::vector<uint8_t> ec_point_formats;
  std::vector<uint16_t> signature_algorithms;
  std::vector<uint16_t> supported_versions;
  // key_share 里的分组顺序及每个 share 的字节数（GREASE share 为 1 字节）。
  std::vector<uint16_t> key_share_groups;
  std::vector<uint32_t> key_share_lengths;
  std::vector<std::string> alpn;
  bool has_grease{false};
  bool has_sni{false};
};

namespace ja3 {

// 是否是 GREASE 值（RFC 8701：0x?a?a）。
bool IsGrease(uint16_t value);

// 从 TLS 记录流（客户端发出的前若干字节）中解析 ClientHello。
// 失败时 error 给出原因，返回 false。
bool ParseClientHello(std::string_view data,
                      ClientHelloInfo* info,
                      std::string* error);

// JA3 字符串（沿用 peet/curl-impersonate 约定：过滤 GREASE 值）。
std::string ComputeJa3(const ClientHelloInfo& info);

// JA3 的 MD5（32 位小写十六进制）。
std::string Md5Hex(std::string_view data);

}  // namespace ja3

namespace ja4 {

// 完整 JA4 字符串（FoxIO 格式，如
// "t13d1516h2_8daaf6152771_d8a2da3f94cd"）。GREASE 会被过滤。
std::string ComputeJa4(const ClientHelloInfo& info);

}  // namespace ja4

// ===========================================================================
// TLS 指纹配置
// ===========================================================================
//
// 描述"希望发出的 ClientHello"。BoringSSL 的部分字段（扩展顺序、自定义
// 扩展、padding）不可配置，见 ApplyTlsFingerprint 的说明。
// ===========================================================================
struct TlsFingerprint {
  std::string name;

  // ClientHello legacy_version，Chrome 固定为 0x0303。
  uint16_t legacy_version{0x0303};
  // 有序密码套件（不含 GREASE，GREASE 由 grease 开关在首位插入）。
  std::vector<uint16_t> cipher_suites;
  // 期望的扩展类型顺序（不含 GREASE；仅用于对比/期望 JA3）。
  std::vector<uint16_t> extensions;
  std::vector<uint16_t> supported_groups;
  // key_share 里实际带密钥的分组；为空时用 BoringSSL 默认选择。
  std::vector<uint16_t> key_share_groups;
  std::vector<uint16_t> signature_algorithms;
  std::vector<uint8_t> ec_point_formats{0};
  std::vector<uint16_t> supported_versions{0x0304, 0x0303};
  std::vector<std::string> alpn{"h2", "http/1.1"};
  // cert_compress 声明（当前不实现压缩，仅作记录）。
  std::vector<uint16_t> cert_compression_algorithms;

  bool grease{true};                        // RFC 8701 GREASE
  bool permute_extensions{true};            // 扩展顺序随机排列（Chrome ≥ M110）
  bool ech_grease{true};                    // 发送 ECH GREASE（0xfe0d）
  bool alps{true};                          // 发送 ALPS（application_settings）
  bool ocsp_stapling{true};                 // 发送 status_request
  bool signed_certificate_timestamp{true};  // 发送 SCT（0x0012）
  bool renegotiate_explicit{true};          // 发送 renegotiation_info（0xff01）
  // 发送 trust_anchors（0xca34，空列表）。Chrome 152+ 才有。
  bool trust_anchors{false};
  uint16_t alps_codepoint{17613};  // 0x44cd（新版）/ 0x4469（旧版）
  // ALPS 在 h2 上的应用设置负载；为空时由 H2 SETTINGS 生成。
  std::string alps_settings;

  // 期望的 JA3（可为空）。Chrome 的扩展顺序每次连接都会变，这里只是样本。
  std::string expected_ja3;

  [[nodiscard]] std::string ToJA3String() const;
};

// 把指纹中属于 SSL_CTX 的部分应用上去（密码套件/分组/sigalgs/ALPN/GREASE/
// 证书压缩/协议版本）。可缓存 SSL_CTX 复用。
bool ApplyTlsFingerprintContext(SSL_CTX* ctx,
                                const TlsFingerprint& fingerprint,
                                std::string* error);

// 把指纹中必须逐连接应用的部分应用上去（扩展随机排列/ECH grease/OCSP/SCT/
// renegotiation/ALPS/key_share）。alps_settings 是 ALPS 的 h2 应用设置负载。
bool ApplyTlsFingerprintConnection(SSL* ssl,
                                   const TlsFingerprint& fingerprint,
                                   std::string_view alps_settings,
                                   std::string* error);

// 常用指纹预设。返回的引用在整个进程生命周期内有效。
namespace tls_fingerprints {

const TlsFingerprint& Chrome();
const TlsFingerprint& Chrome120();
const TlsFingerprint& Firefox();
const TlsFingerprint& Safari();
// 按名称查找（大小写不敏感），支持 "chrome"/"chrome_131"/"firefox"/"safari"。
const TlsFingerprint* Find(std::string_view name);
// 按旧接口的 id 查找：0/1=Chrome, 2=Firefox, 3=Safari。
const TlsFingerprint* FindById(int32_t id);
// 全部预设名称。
std::vector<std::string> Names();

}  // namespace tls_fingerprints

}  // namespace net
