#include "network/tls_fingerprint.h"

#include <openssl/md5.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

#include "base/hash_map.h"

namespace net {
namespace {

// ---------------------------------------------------------------------------
// 线格式读取（大端）
// ---------------------------------------------------------------------------
class Reader {
 public:
  explicit Reader(std::string_view data) : data_(data) {}

  bool ReadU8(uint8_t* out) {
    if (offset_ + 1 > data_.size()) {
      return false;
    }
    *out = static_cast<uint8_t>(data_[offset_]);
    offset_ += 1;
    return true;
  }

  bool ReadU16(uint16_t* out) {
    if (offset_ + 2 > data_.size()) {
      return false;
    }
    *out = static_cast<uint16_t>((static_cast<uint8_t>(data_[offset_]) << 8) |
                                 static_cast<uint8_t>(data_[offset_ + 1]));
    offset_ += 2;
    return true;
  }

  bool ReadU24(uint32_t* out) {
    if (offset_ + 3 > data_.size()) {
      return false;
    }
    *out =
        (static_cast<uint32_t>(static_cast<uint8_t>(data_[offset_])) << 16) |
        (static_cast<uint32_t>(static_cast<uint8_t>(data_[offset_ + 1])) << 8) |
        static_cast<uint8_t>(data_[offset_ + 2]);
    offset_ += 3;
    return true;
  }

  bool Skip(size_t count) {
    if (offset_ + count > data_.size()) {
      return false;
    }
    offset_ += count;
    return true;
  }

  bool ReadBytes(size_t count, std::string_view* out) {
    if (offset_ + count > data_.size()) {
      return false;
    }
    *out = data_.substr(offset_, count);
    offset_ += count;
    return true;
  }

  [[nodiscard]] size_t remaining() const { return data_.size() - offset_; }

 private:
  std::string_view data_;
  size_t offset_{0};
};

// ---------------------------------------------------------------------------
// 名字映射
// ---------------------------------------------------------------------------
const char* CipherName(uint16_t id) {
  switch (id) {
    case 0x1301:
      return "TLS_AES_128_GCM_SHA256";
    case 0x1302:
      return "TLS_AES_256_GCM_SHA384";
    case 0x1303:
      return "TLS_CHACHA20_POLY1305_SHA256";
    case 0xc02b:
      return "ECDHE-ECDSA-AES128-GCM-SHA256";
    case 0xc02f:
      return "ECDHE-RSA-AES128-GCM-SHA256";
    case 0xc02c:
      return "ECDHE-ECDSA-AES256-GCM-SHA384";
    case 0xc030:
      return "ECDHE-RSA-AES256-GCM-SHA384";
    case 0xcca9:
      return "ECDHE-ECDSA-CHACHA20-POLY1305";
    case 0xcca8:
      return "ECDHE-RSA-CHACHA20-POLY1305";
    case 0xc013:
      return "ECDHE-RSA-AES128-SHA";
    case 0xc014:
      return "ECDHE-RSA-AES256-SHA";
    case 0xc00a:
      return "ECDHE-ECDSA-AES256-SHA";
    case 0xc009:
      return "ECDHE-ECDSA-AES128-SHA";
    case 0xc008:
      return "ECDHE-ECDSA-DES-CBC3-SHA";
    case 0xc012:
      return "ECDHE-RSA-DES-CBC3-SHA";
    case 0x009c:
      return "AES128-GCM-SHA256";
    case 0x009d:
      return "AES256-GCM-SHA384";
    case 0x002f:
      return "AES128-SHA";
    case 0x0035:
      return "AES256-SHA";
    case 0x000a:
      return "DES-CBC3-SHA";
    default:
      return nullptr;
  }
}

std::string ToHex(uint16_t value) {
  char buffer[8];
  std::snprintf(buffer, sizeof(buffer), "%04x", value);
  return buffer;
}

std::string ToHexByte(uint8_t value) {
  char buffer[4];
  std::snprintf(buffer, sizeof(buffer), "%02x", value);
  return buffer;
}

std::string JoinHex(const std::vector<uint16_t>& values) {
  std::string result;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i != 0) {
      result.push_back('-');
    }
    result += ToHex(values[i]);
  }
  return result;
}

std::string LowerAscii(std::string_view text) {
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(), [](char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  });
  return result;
}

// 过滤掉当前 BoringSSL 不认识的密码套件，保持原顺序。
std::string BuildCipherString(const std::vector<uint16_t>& ciphers) {
  std::string key;
  for (uint16_t id : ciphers) {
    key += ToHex(id);
  }
  static std::mutex mutex;
  static base::NodeHashMap<std::string, std::string> cache;
  {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = cache.find(key);
    if (it != cache.end()) {
      return it->second;
    }
  }

  SSL_CTX* scratch = SSL_CTX_new(TLS_method());
  std::string result;
  if (scratch != nullptr) {
    for (uint16_t id : ciphers) {
      const char* name = CipherName(id);
      if (name == nullptr) {
        continue;
      }
      // 每次调用都会重置 scratch 的密码列表，只用它的返回值判断是否支持。
      if (SSL_CTX_set_strict_cipher_list(scratch, name) == 1) {
        if (!result.empty()) {
          result.push_back(':');
        }
        result += name;
      }
    }
    SSL_CTX_free(scratch);
  }

  std::lock_guard<std::mutex> lock(mutex);
  cache[key] = result;
  return result;
}

// 过滤掉当前 BoringSSL 不支持的分组，保持原顺序。
std::vector<uint16_t> FilterGroupsWithContext(
    SSL_CTX* ctx,
    const std::vector<uint16_t>& groups) {
  std::vector<uint16_t> result;
  for (uint16_t id : groups) {
    if (SSL_CTX_set1_group_ids(ctx, &id, 1) == 1) {
      result.push_back(id);
    }
  }
  return result;
}

}  // namespace

// ===========================================================================
// JA3
// ===========================================================================
namespace ja3 {

bool IsGrease(uint16_t value) {
  return (value & 0x0f0f) == 0x0a0a;
}

bool ParseClientHello(std::string_view data,
                      ClientHelloInfo* info,
                      std::string* error) {
  *info = ClientHelloInfo{};
  size_t offset = 0;
  bool found = false;

  // 遍历 TLS record，找到第一条 handshake: ClientHello。
  while (offset + 5 <= data.size()) {
    const uint8_t content_type = static_cast<uint8_t>(data[offset]);
    const uint16_t record_len =
        static_cast<uint16_t>((static_cast<uint8_t>(data[offset + 3]) << 8) |
                              static_cast<uint8_t>(data[offset + 4]));
    if (offset + 5 + record_len > data.size()) {
      break;
    }
    std::string_view record = data.substr(offset + 5, record_len);
    offset += 5 + record_len;
    if (content_type != 22 || record.size() < 4) {
      continue;
    }
    const uint8_t handshake_type = static_cast<uint8_t>(record[0]);
    if (handshake_type != 1) {
      continue;
    }
    const uint32_t handshake_len =
        (static_cast<uint32_t>(static_cast<uint8_t>(record[1])) << 16) |
        (static_cast<uint32_t>(static_cast<uint8_t>(record[2])) << 8) |
        static_cast<uint8_t>(record[3]);
    if (record.size() < 4 + handshake_len) {
      if (error != nullptr) {
        *error = "ClientHello 记录不完整";
      }
      return false;
    }
    record = record.substr(4, handshake_len);

    Reader reader(record);
    if (!reader.ReadU16(&info->legacy_version)) {
      break;
    }
    if (!reader.Skip(32)) {  // random
      break;
    }
    uint8_t session_id_len = 0;
    if (!reader.ReadU8(&session_id_len) || !reader.Skip(session_id_len)) {
      break;
    }
    uint16_t cipher_len = 0;
    if (!reader.ReadU16(&cipher_len) || cipher_len % 2 != 0) {
      break;
    }
    std::string_view ciphers;
    if (!reader.ReadBytes(cipher_len, &ciphers)) {
      break;
    }
    for (size_t i = 0; i + 2 <= ciphers.size(); i += 2) {
      const uint16_t id =
          static_cast<uint16_t>((static_cast<uint8_t>(ciphers[i]) << 8) |
                                static_cast<uint8_t>(ciphers[i + 1]));
      info->cipher_suites.push_back(id);
      if (IsGrease(id)) {
        info->has_grease = true;
      }
    }
    uint8_t compression_len = 0;
    if (!reader.ReadU8(&compression_len) || !reader.Skip(compression_len)) {
      break;
    }
    uint16_t extensions_len = 0;
    if (!reader.ReadU16(&extensions_len)) {
      break;
    }
    std::string_view extensions;
    if (!reader.ReadBytes(extensions_len, &extensions)) {
      break;
    }

    Reader ext_reader(extensions);
    bool bad_extension = false;
    while (ext_reader.remaining() >= 4) {
      uint16_t type = 0;
      uint16_t length = 0;
      if (!ext_reader.ReadU16(&type) || !ext_reader.ReadU16(&length)) {
        bad_extension = true;
        break;
      }
      std::string_view body;
      if (!ext_reader.ReadBytes(length, &body)) {
        bad_extension = true;
        break;
      }
      info->extensions.push_back(type);
      if (type == 0x0000) {
        info->has_sni = true;
      }
      if (IsGrease(type)) {
        info->has_grease = true;
      }

      Reader body_reader(body);
      switch (type) {
        case 0x000a: {  // supported_groups
          uint16_t list_len = 0;
          if (!body_reader.ReadU16(&list_len)) {
            break;
          }
          std::string_view list;
          if (!body_reader.ReadBytes(list_len, &list)) {
            break;
          }
          for (size_t i = 0; i + 2 <= list.size(); i += 2) {
            info->supported_groups.push_back(
                static_cast<uint16_t>((static_cast<uint8_t>(list[i]) << 8) |
                                      static_cast<uint8_t>(list[i + 1])));
          }
          break;
        }
        case 0x000b: {  // ec_point_formats
          uint8_t list_len = 0;
          if (!body_reader.ReadU8(&list_len)) {
            break;
          }
          std::string_view list;
          if (!body_reader.ReadBytes(list_len, &list)) {
            break;
          }
          for (char c : list) {
            info->ec_point_formats.push_back(static_cast<uint8_t>(c));
          }
          break;
        }
        case 0x000d: {  // signature_algorithms
          uint16_t list_len = 0;
          if (!body_reader.ReadU16(&list_len)) {
            break;
          }
          std::string_view list;
          if (!body_reader.ReadBytes(list_len, &list)) {
            break;
          }
          for (size_t i = 0; i + 2 <= list.size(); i += 2) {
            info->signature_algorithms.push_back(
                static_cast<uint16_t>((static_cast<uint8_t>(list[i]) << 8) |
                                      static_cast<uint8_t>(list[i + 1])));
          }
          break;
        }
        case 0x0010: {  // ALPN
          uint16_t list_len = 0;
          if (!body_reader.ReadU16(&list_len)) {
            break;
          }
          std::string_view list;
          if (!body_reader.ReadBytes(list_len, &list)) {
            break;
          }
          Reader alpn_reader(list);
          while (alpn_reader.remaining() >= 1) {
            uint8_t proto_len = 0;
            std::string_view proto;
            if (!alpn_reader.ReadU8(&proto_len) ||
                !alpn_reader.ReadBytes(proto_len, &proto)) {
              break;
            }
            info->alpn.emplace_back(proto);
          }
          break;
        }
        case 0x0033: {  // key_share
          uint16_t list_len = 0;
          if (!body_reader.ReadU16(&list_len)) {
            break;
          }
          std::string_view list;
          if (!body_reader.ReadBytes(list_len, &list)) {
            break;
          }
          Reader share_reader(list);
          while (share_reader.remaining() >= 4) {
            uint16_t group = 0;
            uint16_t share_len = 0;
            if (!share_reader.ReadU16(&group) ||
                !share_reader.ReadU16(&share_len) ||
                !share_reader.Skip(share_len)) {
              break;
            }
            info->key_share_groups.push_back(group);
            info->key_share_lengths.push_back(share_len);
          }
          break;
        }
        case 0x002b: {  // supported_versions
          uint8_t list_len = 0;
          if (!body_reader.ReadU8(&list_len)) {
            break;
          }
          std::string_view list;
          if (!body_reader.ReadBytes(list_len, &list)) {
            break;
          }
          for (size_t i = 0; i + 2 <= list.size(); i += 2) {
            info->supported_versions.push_back(
                static_cast<uint16_t>((static_cast<uint8_t>(list[i]) << 8) |
                                      static_cast<uint8_t>(list[i + 1])));
          }
          break;
        }
        default:
          break;
      }
    }
    if (bad_extension) {
      if (error != nullptr) {
        *error = "扩展解析失败";
      }
      return false;
    }
    found = true;
    break;
  }

  if (!found) {
    if (error != nullptr) {
      *error = "没有找到 ClientHello";
    }
    return false;
  }
  return true;
}

std::string ComputeJa3(const ClientHelloInfo& info) {
  std::vector<uint16_t> ciphers;
  for (uint16_t id : info.cipher_suites) {
    if (!IsGrease(id)) {
      ciphers.push_back(id);
    }
  }
  std::vector<uint16_t> extensions;
  for (uint16_t id : info.extensions) {
    if (!IsGrease(id)) {
      extensions.push_back(id);
    }
  }
  std::vector<uint16_t> groups;
  for (uint16_t id : info.supported_groups) {
    if (!IsGrease(id)) {
      groups.push_back(id);
    }
  }
  std::vector<uint8_t> point_formats = info.ec_point_formats;

  std::string result;
  result += std::to_string(info.legacy_version);
  result.push_back(',');
  result += JoinHex(ciphers);
  result.push_back(',');
  result += JoinHex(extensions);
  result.push_back(',');
  result += JoinHex(groups);
  result.push_back(',');
  for (size_t i = 0; i < point_formats.size(); ++i) {
    if (i != 0) {
      result.push_back('-');
    }
    result += ToHexByte(point_formats[i]);
  }
  return result;
}

std::string Md5Hex(std::string_view data) {
  uint8_t digest[MD5_DIGEST_LENGTH] = {};
  MD5(reinterpret_cast<const uint8_t*>(data.data()), data.size(), digest);
  static const char kHex[] = "0123456789abcdef";
  std::string result;
  result.reserve(MD5_DIGEST_LENGTH * 2);
  for (uint8_t byte : digest) {
    result.push_back(kHex[byte >> 4]);
    result.push_back(kHex[byte & 0x0f]);
  }
  return result;
}

}  // namespace ja3

// ===========================================================================
// TlsFingerprint
// ===========================================================================
std::string TlsFingerprint::ToJA3String() const {
  std::string result;
  result += std::to_string(legacy_version);
  result.push_back(',');
  result += JoinHex(cipher_suites);
  result.push_back(',');
  result += JoinHex(extensions);
  result.push_back(',');
  result += JoinHex(supported_groups);
  result.push_back(',');
  for (size_t i = 0; i < ec_point_formats.size(); ++i) {
    if (i != 0) {
      result.push_back('-');
    }
    result += ToHexByte(ec_point_formats[i]);
  }
  return result;
}

// ===========================================================================
// 应用指纹
// ===========================================================================
bool ApplyTlsFingerprintContext(SSL_CTX* ctx,
                                const TlsFingerprint& fingerprint,
                                std::string* error) {
  std::string ignored;
  std::string* err = error != nullptr ? error : &ignored;
  err->clear();

  const std::string cipher_string =
      BuildCipherString(fingerprint.cipher_suites);
  if (cipher_string.empty()) {
    *err = "没有可用的密码套件";
    return false;
  }
  if (SSL_CTX_set_strict_cipher_list(ctx, cipher_string.c_str()) != 1) {
    *err = "SSL_CTX_set_strict_cipher_list 失败: " + cipher_string;
    return false;
  }

  if (!fingerprint.supported_groups.empty()) {
    std::vector<uint16_t> groups =
        FilterGroupsWithContext(ctx, fingerprint.supported_groups);
    if (groups.empty()) {
      *err = "没有可用的 TLS 分组";
      return false;
    }
    if (SSL_CTX_set1_group_ids(ctx, groups.data(), groups.size()) != 1) {
      *err = "SSL_CTX_set1_group_ids 失败";
      return false;
    }
  }

  // Chromium 用 verify_algorithm_prefs（不走字符串形式），GREASE sigalg 由
  // BoringSSL 在开启 GREASE 时自动插入。
  if (!fingerprint.signature_algorithms.empty()) {
    if (SSL_CTX_set_verify_algorithm_prefs(
            ctx, fingerprint.signature_algorithms.data(),
            fingerprint.signature_algorithms.size()) != 1) {
      *err = "SSL_CTX_set_verify_algorithm_prefs 失败";
      return false;
    }
  }

  if (!fingerprint.alpn.empty()) {
    std::string wire;
    for (const std::string& proto : fingerprint.alpn) {
      wire.push_back(static_cast<char>(proto.size()));
      wire += proto;
    }
    if (SSL_CTX_set_alpn_protos(ctx,
                                reinterpret_cast<const uint8_t*>(wire.data()),
                                static_cast<unsigned>(wire.size())) != 0) {
      *err = "SSL_CTX_set_alpn_protos 失败";
      return false;
    }
  }

  SSL_CTX_set_grease_enabled(ctx, fingerprint.grease ? 1 : 0);
  if (SSL_CTX_set_min_proto_version(ctx, TLS1_2_VERSION) != 1) {
    *err = "SSL_CTX_set_min_proto_version 失败";
    return false;
  }
  SSL_CTX_set_max_proto_version(ctx, TLS1_3_VERSION);
  return true;
}

bool ApplyTlsFingerprintConnection(SSL* ssl,
                                   const TlsFingerprint& fingerprint,
                                   std::string_view alps_settings,
                                   std::string* error) {
  std::string ignored;
  std::string* err = error != nullptr ? error : &ignored;
  err->clear();

  // key_share 只能挑已启用的分组；设置失败时退回 BoringSSL 默认选择。
  if (!fingerprint.key_share_groups.empty()) {
    std::vector<uint16_t> shares;
    for (uint16_t id : fingerprint.key_share_groups) {
      if (std::find(fingerprint.supported_groups.begin(),
                    fingerprint.supported_groups.end(),
                    id) != fingerprint.supported_groups.end()) {
        shares.push_back(id);
      }
    }
    if (!shares.empty()) {
      SSL_set1_client_key_shares(ssl, shares.data(), shares.size());
    }
  }

  SSL_set_permute_extensions(ssl, fingerprint.permute_extensions ? 1 : 0);
  SSL_set_enable_ech_grease(ssl, fingerprint.ech_grease ? 1 : 0);
  if (fingerprint.ocsp_stapling) {
    SSL_enable_ocsp_stapling(ssl);
  }
  if (fingerprint.signed_certificate_timestamp) {
    SSL_enable_signed_cert_timestamps(ssl);
  }
  if (fingerprint.renegotiate_explicit) {
    SSL_set_renegotiate_mode(ssl, ssl_renegotiate_explicit);
  }
  if (fingerprint.trust_anchors) {
    // 空列表也会发送 trust_anchors 扩展（Chrome 152+ 的行为）。
    SSL_set1_requested_trust_anchors(ssl, nullptr, 0);
  }

  if (fingerprint.alps && !alps_settings.empty() &&
      std::find(fingerprint.alpn.begin(), fingerprint.alpn.end(), "h2") !=
          fingerprint.alpn.end()) {
    SSL_set_alps_use_new_codepoint(ssl,
                                   fingerprint.alps_codepoint == 17613 ? 1 : 0);
    if (SSL_add_application_settings(
            ssl, reinterpret_cast<const uint8_t*>("h2"), 2,
            reinterpret_cast<const uint8_t*>(alps_settings.data()),
            alps_settings.size()) != 1) {
      *err = "SSL_add_application_settings 失败";
      return false;
    }
  }
  return true;
}

// ===========================================================================
// 预置指纹
// ===========================================================================
namespace tls_fingerprints {
namespace {

// Chrome 的密码套件顺序（TLS1.3 在前，15 个，无 DHE/3DES）。
const std::vector<uint16_t>& ChromeCiphers() {
  static const std::vector<uint16_t> ciphers = {
      0x1301, 0x1302, 0x1303, 0xc02b, 0xc02f, 0xc02c, 0xc030, 0xcca9,
      0xcca8, 0xc013, 0xc014, 0x009c, 0x009d, 0x002f, 0x0035,
  };
  return ciphers;
}

// Chrome 的签名算法顺序（Chromium kVerifyPrefs）。
const std::vector<uint16_t>& ChromeSigalgs() {
  static const std::vector<uint16_t> sigalgs = {
      0x0403, 0x0804, 0x0401, 0x0503, 0x0805, 0x0501, 0x0806, 0x0601,
      0x0201,
  };
  return sigalgs;
}

TlsFingerprint MakeChrome(bool hybrid_pq, uint16_t alps_codepoint) {
  TlsFingerprint fp;
  fp.name = hybrid_pq ? "chrome_131" : "chrome_120";
  fp.cipher_suites = ChromeCiphers();
  fp.signature_algorithms = ChromeSigalgs();
  // M131 起用 X25519MLKEM768；M120 用 X25519Kyber768Draft00。
  fp.supported_groups =
      hybrid_pq ? std::vector<uint16_t>{0x11ec, 0x001d, 0x0017, 0x0018}
                : std::vector<uint16_t>{0x6399, 0x001d, 0x0017, 0x0018};
  fp.key_share_groups = {fp.supported_groups[0], 0x001d};
  // 扩展集合（顺序每次连接随机，这里只是参考集合）。
  fp.extensions = {
      0x0000,  // server_name
      0x0005,  // status_request
      0x000a,  // supported_groups
      0x000b,  // ec_point_formats
      0x000d,  // signature_algorithms
      0x0010,  // ALPN
      0x0012,  // signed_certificate_timestamp
      0x0017,  // extended_master_secret
      0x001b,  // compress_certificate
      0x0023,  // session_ticket
      0x002b,  // supported_versions
      0x002d,  // psk_key_exchange_modes
      0x0033,  // key_share
      alps_codepoint,
      0xfe0d,  // ECH grease
  };
  fp.cert_compression_algorithms = {2};  // brotli
  fp.alps_codepoint = alps_codepoint;
  fp.grease = true;
  fp.permute_extensions = true;  // Chrome >= M110 每次连接随机扩展顺序
  fp.ech_grease = true;
  fp.ocsp_stapling = true;
  fp.signed_certificate_timestamp = true;
  fp.renegotiate_explicit = true;
  return fp;
}

}  // namespace

const TlsFingerprint& Chrome() {
  static const TlsFingerprint fp = MakeChrome(true, 17613);
  return fp;
}

const TlsFingerprint& Chrome120() {
  static const TlsFingerprint fp = MakeChrome(false, 17513);
  return fp;
}

const TlsFingerprint& Firefox() {
  static const TlsFingerprint fp = [] {
    TlsFingerprint out;
    out.name = "firefox_128";
    out.grease = false;
    out.permute_extensions = false;
    out.ech_grease = true;  // Firefox 157 发送 ECH GREASE
    out.alps = false;
    out.ocsp_stapling = true;
    out.signed_certificate_timestamp = true;
    out.renegotiate_explicit = true;
    out.cipher_suites = {
        0x1301, 0x1303, 0x1302, 0xc02b, 0xc02f, 0xcca9, 0xcca8, 0xc02c, 0xc030,
        0xc00a, 0xc009, 0xc013, 0xc014, 0x009c, 0x009d, 0x002f, 0x0035,
    };
    out.supported_groups = {0x11ec, 0x001d, 0x0017, 0x0018, 0x0019};
    out.key_share_groups = {0x11ec, 0x001d, 0x0017};
    out.signature_algorithms = {
        0x0403, 0x0503, 0x0603, 0x0804, 0x0805, 0x0806,
        0x0401, 0x0501, 0x0601, 0x0203, 0x0201,
    };
    out.extensions = {0x0000, 0x0017, 0xff01, 0x000a, 0x000b, 0x0023,
                      0x0010, 0x0005, 0x0022, 0x0012, 0x0033, 0x002b,
                      0x000d, 0x002d, 0x001c, 0x001b, 0xfe0d};
    out.cert_compression_algorithms = {1, 2, 3};  // zlib/brotli/zstd
    out.alpn = {"h2", "http/1.1"};
    return out;
  }();
  return fp;
}

const TlsFingerprint& Safari() {
  static const TlsFingerprint fp = [] {
    TlsFingerprint out;
    out.name = "safari_18";
    out.grease = false;
    out.permute_extensions = false;
    out.ech_grease = false;
    out.alps = false;
    out.ocsp_stapling = true;
    out.signed_certificate_timestamp = true;
    out.renegotiate_explicit = true;
    out.cipher_suites = {
        0x1301, 0x1302, 0x1303, 0xc02c, 0xc02b, 0xcca9, 0xc030,
        0xc02f, 0xcca8, 0xc00a, 0xc009, 0xc014, 0xc013, 0x009d,
        0x009c, 0x0035, 0x002f, 0xc008, 0xc012, 0x000a,
    };
    out.supported_groups = {0x001d, 0x0017, 0x0018, 0x0019};
    out.key_share_groups = {0x001d};
    out.signature_algorithms = {
        0x0403, 0x0804, 0x0401, 0x0503, 0x0805, 0x0501, 0x0806, 0x0601, 0x0201,
    };
    out.extensions = {0x0000, 0x0017, 0xff01, 0x000a, 0x000b, 0x0010, 0x0005,
                      0x000d, 0x0012, 0x0033, 0x002d, 0x002b, 0x001b, 0x0015};
    out.cert_compression_algorithms = {1};  // zlib
    out.alpn = {"h2", "http/1.1"};
    return out;
  }();
  return fp;
}

const TlsFingerprint* Find(std::string_view name) {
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

const TlsFingerprint* FindById(int32_t id) {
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

}  // namespace tls_fingerprints

namespace ja4 {
namespace {

std::string Sha256HexPrefix(std::string_view data) {
  uint8_t digest[SHA256_DIGEST_LENGTH] = {};
  SHA256(reinterpret_cast<const uint8_t*>(data.data()), data.size(), digest);
  static const char kHex[] = "0123456789abcdef";
  std::string result;
  result.reserve(24);
  for (size_t i = 0; i < 6; ++i) {
    result.push_back(kHex[digest[i] >> 4]);
    result.push_back(kHex[digest[i] & 0x0f]);
  }
  return result;
}

std::string JoinHexValues(const std::vector<uint16_t>& values) {
  std::string result;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i != 0) {
      result.push_back(',');
    }
    result += ToHex(values[i]);
  }
  return result;
}

}  // namespace

std::string ComputeJa4(const ClientHelloInfo& info) {
  std::vector<uint16_t> ciphers;
  for (uint16_t id : info.cipher_suites) {
    if (!ja3::IsGrease(id)) {
      ciphers.push_back(id);
    }
  }
  std::vector<uint16_t> extensions;
  for (uint16_t id : info.extensions) {
    if (!ja3::IsGrease(id)) {
      extensions.push_back(id);
    }
  }
  std::vector<uint16_t> sigalgs;
  for (uint16_t id : info.signature_algorithms) {
    if (!ja3::IsGrease(id)) {
      sigalgs.push_back(id);
    }
  }

  char prefix[16];
  const char* version =
      std::find(info.supported_versions.begin(), info.supported_versions.end(),
                0x0304) != info.supported_versions.end()
          ? "13"
          : "12";
  std::string alpn;
  if (!info.alpn.empty()) {
    const std::string& proto = info.alpn.front();
    alpn.push_back(proto.front());
    alpn.push_back(proto.back());
  } else {
    alpn = "00";
  }
  std::snprintf(prefix, sizeof(prefix), "t%sd%02zu%02zu%s", version,
                ciphers.size(), extensions.size(), alpn.c_str());

  std::vector<uint16_t> sorted_ciphers = ciphers;
  std::sort(sorted_ciphers.begin(), sorted_ciphers.end());
  std::vector<uint16_t> sorted_extensions = extensions;
  std::sort(sorted_extensions.begin(), sorted_extensions.end());

  std::string extension_hash_input;
  for (uint16_t id : sorted_extensions) {
    if (id == 0x0000 || id == 0x0010) {  // JA4 不计 SNI 与 ALPN
      continue;
    }
    if (!extension_hash_input.empty()) {
      extension_hash_input.push_back(',');
    }
    extension_hash_input += ToHex(id);
  }
  extension_hash_input.push_back('_');
  extension_hash_input += JoinHexValues(sigalgs);

  std::string result = prefix;
  result.push_back('_');
  result += Sha256HexPrefix(JoinHexValues(sorted_ciphers));
  result.push_back('_');
  result += Sha256HexPrefix(extension_hash_input);
  return result;
}

}  // namespace ja4

}  // namespace net
