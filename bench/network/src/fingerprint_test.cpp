// 浏览器指纹一致性测试工具：
//   1) 离线驱动 TlsEngine，导出每个 TLS 画像实际发出的 ClientHello（JA3/JA4/字段）；
//   2) 离线驱动 H2Connection，导出实际写出的 h2 前言/SETTINGS/WINDOW_UPDATE；
//   3) --parse=<file> 解析真实浏览器抓到的 ClientHello 记录。
#include <nghttp2/nghttp2.h>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <atomic>
#include <chrono>
#include <string>
#include <thread>
#include <vector>

#include "network/h2_connection.h"
#include "network/h2_fingerprint.h"
#include "network/http.h"
#include "network/network_service.h"
#include "network/tls_engine.h"
#include "network/tls_fingerprint.h"

namespace {

std::string HexList(const std::vector<uint16_t>& values) {
  std::string out;
  char buffer[16];
  for (size_t i = 0; i < values.size(); ++i) {
    std::snprintf(buffer, sizeof(buffer), "%s%04x", i == 0 ? "" : ",",
                  values[i]);
    out += buffer;
  }
  return out;
}

std::string BytesList(const std::vector<uint8_t>& values) {
  std::string out;
  char buffer[8];
  for (size_t i = 0; i < values.size(); ++i) {
    std::snprintf(buffer, sizeof(buffer), "%s%02x", i == 0 ? "" : ",",
                  values[i]);
    out += buffer;
  }
  return out;
}

std::string StringList(const std::vector<std::string>& values) {
  std::string out;
  for (size_t i = 0; i < values.size(); ++i) {
    if (i != 0) out += ",";
    out += values[i];
  }
  return out;
}

void PrintHello(const char* label, const std::string& hello) {
  net::ClientHelloInfo info;
  std::string error;
  if (!net::ja3::ParseClientHello(hello, &info, &error)) {
    std::printf("[%s] parse failed: %s\n", label, error.c_str());
    return;
  }
  const std::string ja3 = net::ja3::ComputeJa3(info);
  const std::string ja4 = net::ja4::ComputeJa4(info);
  std::printf("[%s] bytes=%zu ja3=%s ja3_md5=%s ja4=%s\n", label, hello.size(),
              ja3.c_str(), net::ja3::Md5Hex(ja3).c_str(), ja4.c_str());
  std::printf("  ciphers(%zu)=%s\n", info.cipher_suites.size(),
              HexList(info.cipher_suites).c_str());
  std::printf("  extensions(%zu)=%s\n", info.extensions.size(),
              HexList(info.extensions).c_str());
  std::printf("  groups(%zu)=%s\n", info.supported_groups.size(),
              HexList(info.supported_groups).c_str());
  std::printf("  sigalgs(%zu)=%s\n", info.signature_algorithms.size(),
              HexList(info.signature_algorithms).c_str());
  std::printf("  versions=%s alpn=%s grease=%d sni=%d\n",
              HexList(info.supported_versions).c_str(),
              StringList(info.alpn).c_str(), info.has_grease, info.has_sni);
  std::printf("  key_share_groups=%s key_share_lengths=",
              HexList(info.key_share_groups).c_str());
  for (size_t i = 0; i < info.key_share_lengths.size(); ++i) {
    std::printf("%s%u", i == 0 ? "" : ",", info.key_share_lengths[i]);
  }
  std::printf("\n");
}

void TestTlsPresets() {
  for (const std::string& name : net::tls_fingerprints::Names()) {
    const net::TlsFingerprint* fingerprint =
        net::tls_fingerprints::Find(name);
    if (fingerprint == nullptr) continue;
    net::TlsEngineOptions options;
    options.host = "example.com";
    options.fingerprint = fingerprint;
    options.enable_session_cache = false;
    // ALPS 扩展的负载来自同名 h2 画像的 SETTINGS；缺失时它会整段消失。
    const net::H2Fingerprint* h2 = net::h2_fingerprints::Find(name);
    if (h2 == nullptr) {
      h2 = &net::h2_fingerprints::Chrome();
    }
    options.alps_settings = h2->SerializeSettingsPayload();
    net::TlsEngine engine;
    std::string error;
    if (!engine.Init(options, &error)) {
      std::printf("[%s] init failed: %s\n", name.c_str(), error.c_str());
      continue;
    }
    engine.Handshake(&error);
    PrintHello(name.c_str(), engine.client_hello());
    std::printf("  expected_ja3=%s\n", fingerprint->expected_ja3.c_str());
  }
}

struct H2Wire {
  std::vector<std::pair<uint16_t, uint32_t>> settings;
  uint32_t window_increment{0};
  uint32_t priority_frames{0};
  uint32_t other_frames{0};
};

uint32_t Read24(const unsigned char* p) {
  return (uint32_t{p[0]} << 16) | (uint32_t{p[1]} << 8) | p[2];
}

uint32_t Read32(const unsigned char* p) {
  return (uint32_t{p[0]} << 24) | (uint32_t{p[1]} << 16) |
         (uint32_t{p[2]} << 8) | p[3];
}

std::vector<std::string> DecodeHeaderNames(const std::string& block) {
  std::vector<std::string> names;
  nghttp2_hd_inflater* inflater = nullptr;
  if (nghttp2_hd_inflate_new(&inflater) != 0) {
    return names;
  }
  size_t offset = 0;
  while (offset < block.size()) {
    nghttp2_nv nv{};
    int inflate_flags = 0;
    const ssize_t consumed = nghttp2_hd_inflate_hd2(
        inflater, &nv, &inflate_flags,
        reinterpret_cast<const uint8_t*>(block.data() + offset),
        block.size() - offset, 1);
    if (consumed < 0) {
      break;
    }
    offset += static_cast<size_t>(consumed);
    if ((inflate_flags & NGHTTP2_HD_INFLATE_EMIT) != 0) {
      names.emplace_back(reinterpret_cast<const char*>(nv.name), nv.namelen);
    }
    if ((inflate_flags & NGHTTP2_HD_INFLATE_FINAL) != 0) {
      nghttp2_hd_inflate_end_headers(inflater);
      break;
    }
  }
  nghttp2_hd_inflate_del(inflater);
  return names;
}

void ParseH2Capture(const std::string& wire) {
  H2Wire parsed;
  std::vector<std::string> header_names;
  std::string preface = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
  size_t offset = 0;
  if (wire.compare(0, preface.size(), preface) == 0) {
    offset = preface.size();
  }
  std::string header_block;
  bool in_headers = false;
  while (offset + 9 <= wire.size()) {
    const auto* p = reinterpret_cast<const unsigned char*>(wire.data() + offset);
    const uint32_t length = Read24(p);
    const uint8_t type = p[3];
    const uint8_t flags = p[4];
    const uint32_t stream = Read32(p + 5) & 0x7fffffffu;
    offset += 9;
    if (offset + length > wire.size()) break;
    const unsigned char* payload = p + 9;
    if (type == 4 && stream == 0 && (flags & 0x1) == 0) {
      for (uint32_t i = 0; i + 6 <= length; i += 6) {
        parsed.settings.emplace_back(
            static_cast<uint16_t>((payload[i] << 8) | payload[i + 1]),
            Read32(payload + i + 2));
      }
    } else if (type == 8 && stream == 0 && length >= 4) {
      parsed.window_increment = Read32(payload) & 0x7fffffffu;
    } else if (type == 2) {
      ++parsed.priority_frames;
    } else if (type == 1 && stream != 0 && header_names.empty()) {
      size_t start = 0;
      size_t block_length = length;
      if (flags & 0x8) {  // padded
        const size_t pad = payload[0];
        start = 1;
        block_length = length >= pad + 1 ? length - pad - 1 : 0;
      }
      if (flags & 0x20) {  // priority
        start += 5;
        block_length = block_length > 5 ? block_length - 5 : 0;
      }
      header_block.assign(reinterpret_cast<const char*>(payload + start),
                          block_length);
      in_headers = (flags & 0x4) == 0;
      if (!in_headers) {
        header_names = DecodeHeaderNames(header_block);
      }
    } else if (type == 9 && in_headers) {  // CONTINUATION
      header_block.append(reinterpret_cast<const char*>(payload), length);
      if (flags & 0x4) {
        in_headers = false;
        header_names = DecodeHeaderNames(header_block);
      }
    }
    offset += length;
  }

  std::string settings;
  for (size_t i = 0; i < parsed.settings.size(); ++i) {
    char buffer[32];
    std::snprintf(buffer, sizeof(buffer), "%s%u:%u", i == 0 ? "" : ";",
                  parsed.settings[i].first, parsed.settings[i].second);
    settings += buffer;
  }
  std::string pseudo;
  for (const std::string& name : header_names) {
    if (name == ":method") pseudo += pseudo.empty() ? "m" : ",m";
    else if (name == ":authority") pseudo += pseudo.empty() ? "a" : ",a";
    else if (name == ":scheme") pseudo += pseudo.empty() ? "s" : ",s";
    else if (name == ":path") pseudo += pseudo.empty() ? "p" : ",p";
    else if (name == ":protocol") pseudo += pseudo.empty() ? "u" : ",u";
  }
  if (pseudo.empty()) pseudo = "?";
  char akamai[512];
  std::snprintf(akamai, sizeof(akamai), "%s|%u|%u|%s", settings.c_str(),
                parsed.window_increment, parsed.priority_frames,
                pseudo.c_str());
  std::printf("[h2-captured] bytes=%zu settings=%s window=%u priority=%u "
              "pseudo=%s\n",
              wire.size(), settings.c_str(), parsed.window_increment,
              parsed.priority_frames, pseudo.c_str());
  std::printf("  akamai=%s md5=%s\n", akamai,
              net::ja3::Md5Hex(akamai).c_str());
  std::printf("  header_names=%s\n", [&] {
    std::string joined;
    for (size_t i = 0; i < header_names.size(); ++i) {
      if (i != 0) joined += ",";
      joined += header_names[i];
    }
    return joined;
  }().c_str());
}

H2Wire ParseH2(const std::string& wire) {
  H2Wire result;
  const std::string preface = "PRI * HTTP/2.0\r\n\r\nSM\r\n\r\n";
  size_t offset = 0;
  if (wire.compare(0, preface.size(), preface) == 0) {
    offset = preface.size();
  }
  while (offset + 9 <= wire.size()) {
    const auto* p = reinterpret_cast<const unsigned char*>(wire.data() + offset);
    const uint32_t length = Read24(p);
    const uint8_t type = p[3];
    const uint32_t stream = Read32(p + 5) & 0x7fffffffu;
    offset += 9;
    if (offset + length > wire.size()) break;
    if (type == 4 && stream == 0) {  // SETTINGS
      for (uint32_t i = 0; i + 6 <= length; i += 6) {
        result.settings.emplace_back(
            static_cast<uint16_t>((p[9 + i] << 8) | p[9 + i + 1]),
            Read32(p + 9 + i + 2));
      }
    } else if (type == 8 && length >= 4) {  // WINDOW_UPDATE
      result.window_increment = Read32(p + 9) & 0x7fffffffu;
    } else if (type == 2) {
      ++result.priority_frames;
    } else {
      ++result.other_frames;
    }
    offset += length;
  }
  return result;
}

void TestH2Presets() {
  for (const std::string& name : net::h2_fingerprints::Names()) {
    const net::H2Fingerprint* fingerprint = net::h2_fingerprints::Find(name);
    if (fingerprint == nullptr) continue;
    std::string wire;
    net::H2Connection connection(
        [&wire](const void* data, size_t size) {
          wire.append(static_cast<const char*>(data), size);
          return true;
        },
        *fingerprint);
    std::string error;
    if (!connection.Start(&error)) {
      std::printf("[h2:%s] start failed: %s\n", name.c_str(), error.c_str());
      continue;
    }
    const H2Wire parsed = ParseH2(wire);
    std::string settings_from_wire;
    for (size_t i = 0; i < parsed.settings.size(); ++i) {
      char buffer[32];
      std::snprintf(buffer, sizeof(buffer), "%s%u:%u", i == 0 ? "" : ";",
                    parsed.settings[i].first, parsed.settings[i].second);
      settings_from_wire += buffer;
    }
    char akamai[256];
    std::string pseudo;
    for (size_t i = 0; i < fingerprint->pseudo_header_order.size(); ++i) {
      if (i != 0) pseudo += ',';
      pseudo += fingerprint->pseudo_header_order[i];
    }
    std::snprintf(akamai, sizeof(akamai), "%s|%u|%u|%s",
                  settings_from_wire.c_str(), parsed.window_increment,
                  parsed.priority_frames, pseudo.c_str());
    std::printf("[h2:%s] bytes=%zu settings=%s window=%u priority=%u "
                "other=%u\n",
                name.c_str(), wire.size(), settings_from_wire.c_str(),
                parsed.window_increment, parsed.priority_frames,
                parsed.other_frames);
    std::printf("  wire_akamai=%s md5=%s\n", akamai,
                net::ja3::Md5Hex(akamai).c_str());
    const std::string expected = fingerprint->ToAkamaiString();
    std::printf("  model_akamai=%s md5=%s match=%d\n", expected.c_str(),
                net::ja3::Md5Hex(expected).c_str(),
                expected == akamai ? 1 : 0);
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::string parse_file;
  std::string parse_h2_file;
  std::string http1_url;
  std::string h2_url;
  std::string h3_url;
  std::string h3_proxy;
  int h3_repeat = 1;
  int h3_concurrent = 0;
  bool h3_no_reuse = false;
  bool h3_session = false;
  bool h3_migrate = false;
  bool h3_quiet = false;
  bool h3_mixed = false;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg.rfind("--parse=", 0) == 0) {
      parse_file = arg.substr(8);
    } else if (arg.rfind("--parse-h2=", 0) == 0) {
      parse_h2_file = arg.substr(11);
    } else if (arg.rfind("--http1=", 0) == 0) {
      http1_url = arg.substr(8);
    } else if (arg.rfind("--h2=", 0) == 0) {
      h2_url = arg.substr(5);
    } else if (arg.rfind("--h3-repeat=", 0) == 0) {
      h3_repeat = std::max(1, std::atoi(arg.c_str() + 12));
    } else if (arg.rfind("--h3-concurrent=", 0) == 0) {
      h3_concurrent = std::max(0, std::atoi(arg.c_str() + 16));
    } else if (arg == "--h3-mixed") {
      h3_mixed = true;
    } else if (arg == "--h3-no-reuse") {
      h3_no_reuse = true;
    } else if (arg == "--h3-session") {
      h3_session = true;
    } else if (arg == "--h3-migrate") {
      h3_migrate = true;
    } else if (arg == "--h3-quiet") {
      h3_quiet = true;
    } else if (arg.rfind("--h3-proxy=", 0) == 0) {
      h3_proxy = arg.substr(11);
    } else if (arg.rfind("--h3=", 0) == 0) {
      h3_url = arg.substr(5);
    }
  }
  if (!h3_url.empty()) {
    net::NetworkService service;
    service.SetReuseConnections(!h3_no_reuse);
    if (!service.Start()) {
      std::fprintf(stderr, "service start failed\n");
      return 1;
    }
    if (h3_concurrent > 0) {
      // 先建好连接，再并发发 N 个请求，验证同一 QUIC 连接上的 H3 多路复用。
      net::HttpRequest warmup;
      warmup.url = h3_url;
      warmup.http_version = 3;
      warmup.browser_profile = "chrome";
      warmup.timeout_ms = 15000;
      const net::HttpResponse warm = service.Execute(std::move(warmup));
      std::printf("[h3-warmup] success=%d status=%d\n", warm.success ? 1 : 0,
                  warm.status_code);
      if (!warm.success) {
        service.Stop();
        return 2;
      }
      std::atomic<int> succeeded{0};
      std::vector<std::thread> workers;
      workers.reserve(static_cast<size_t>(h3_concurrent));
      for (int i = 0; i < h3_concurrent; ++i) {
        workers.emplace_back([&service, &succeeded, &h3_url, i]() {
          net::HttpRequest request;
          request.url = h3_url;
          request.http_version = 3;
          request.browser_profile = "chrome";
          request.timeout_ms = 15000;
          const net::HttpResponse response = service.Execute(std::move(request));
          if (response.success) {
            succeeded.fetch_add(1, std::memory_order_relaxed);
          } else {
            std::printf("[h3-concurrent#%d] failed: %s\n", i,
                        response.error_message.c_str());
          }
        });
      }
      for (auto& worker : workers) {
        worker.join();
      }
      const net::NetworkService::Stats stats = service.GetStats();
      std::printf(
          "[h3-concurrent] ok=%d/%d quic_created=%llu quic_reused=%llu\n",
          succeeded.load(std::memory_order_relaxed), h3_concurrent,
          static_cast<unsigned long long>(stats.quic_connections_created),
          static_cast<unsigned long long>(stats.quic_connections_reused));
      service.Stop();
      return succeeded.load(std::memory_order_relaxed) == h3_concurrent ? 0
                                                                        : 2;
    }
    if (h3_mixed) {
      net::HttpRequest warmup;
      warmup.url = h3_url;
      warmup.http_version = 3;
      warmup.browser_profile = "chrome";
      warmup.timeout_ms = 15000;
      const net::HttpResponse warm = service.Execute(std::move(warmup));
      if (!warm.success) {
        std::printf("[h3-mixed] warmup failed: %s\n",
                    warm.error_message.c_str());
        service.Stop();
        return 2;
      }
      std::string hang_url = h3_url;
      hang_url += hang_url.back() == '/' ? "hang" : "/hang";
      bool slow_ok = false;
      bool slow_timed_out = false;
      bool fast_ok = false;
      std::thread slow([&]() {
        net::HttpRequest request;
        request.url = hang_url;
        request.http_version = 3;
        request.browser_profile = "chrome";
        request.timeout_ms = 800;
        const net::HttpResponse response = service.Execute(std::move(request));
        slow_ok = response.success;
        slow_timed_out =
            response.error_message.find("超时") != std::string::npos;
      });
      std::this_thread::sleep_for(std::chrono::milliseconds(100));
      std::thread fast([&]() {
        net::HttpRequest request;
        request.url = h3_url;
        request.http_version = 3;
        request.browser_profile = "chrome";
        request.timeout_ms = 5000;
        const net::HttpResponse response = service.Execute(std::move(request));
        fast_ok = response.success;
      });
      slow.join();
      fast.join();
      const net::NetworkService::Stats stats = service.GetStats();
      std::printf(
          "[h3-mixed] slow_ok=%d slow_timeout=%d fast_ok=%d "
          "quic_created=%llu quic_reused=%llu\n",
          slow_ok ? 1 : 0, slow_timed_out ? 1 : 0, fast_ok ? 1 : 0,
          static_cast<unsigned long long>(stats.quic_connections_created),
          static_cast<unsigned long long>(stats.quic_connections_reused));
      service.Stop();
      return (!slow_ok && slow_timed_out && fast_ok &&
              stats.quic_connections_created == 1)
                 ? 0
                 : 2;
    }
    bool all_ok = true;
    int ok_count = 0;
    double sum_total_ms = 0.0;
    const auto loop_start = std::chrono::steady_clock::now();
    for (int i = 0; i < h3_repeat; ++i) {
      net::HttpRequest request;
      request.url = h3_url;
      request.http_version = 3;
      request.browser_profile = "chrome";
      request.proxy = h3_proxy;
      request.enable_tls_session_cache = h3_session;
      request.enable_quic_migration = h3_migrate;
      request.timeout_ms = 15000;
      const net::HttpResponse response = service.Execute(std::move(request));
      if (!h3_quiet) {
        std::printf(
            "[h3#%d] success=%d status=%d protocol=%s alpn=%s body=%zu "
            "connect_ms=%.2f total_ms=%.2f error=%s\n",
            i, response.success ? 1 : 0, response.status_code,
            response.protocol.c_str(), response.alpn.c_str(),
            response.body.size(), response.connect_time_ms,
            response.total_time_ms, response.error_message.c_str());
      }
      if (response.success) {
        ++ok_count;
      }
      sum_total_ms += response.total_time_ms;
      all_ok = all_ok && response.success;
    }
    const net::NetworkService::Stats stats = service.GetStats();
    if (h3_quiet) {
      const double wall_ms =
          std::chrono::duration<double, std::milli>(
              std::chrono::steady_clock::now() - loop_start)
              .count();
      std::printf(
          "[h3-bench] requests=%d ok=%d wall_ms=%.1f sum_ms=%.1f "
          "gap_per_req_ms=%.2f\n",
          h3_repeat, ok_count, wall_ms, sum_total_ms,
          (wall_ms - sum_total_ms) / std::max(1, h3_repeat));
    }
    std::printf("[h3-stats] quic_created=%llu quic_reused=%llu\n",
                static_cast<unsigned long long>(
                    stats.quic_connections_created),
                static_cast<unsigned long long>(
                    stats.quic_connections_reused));
    service.Stop();
    return all_ok ? 0 : 2;
  }
  if (!h2_url.empty()) {
    net::NetworkService service;
    service.SetReuseConnections(false);
    if (!service.Start()) {
      std::fprintf(stderr, "service start failed\n");
      return 1;
    }
    net::HttpRequest request;
    request.url = h2_url;
    request.http_version = 2;
    request.browser_profile = "chrome";
    request.timeout_ms = 5000;
    const net::HttpResponse response = service.Execute(std::move(request));
    std::printf("[h2] success=%d status=%d protocol=%s alpn=%s error=%s\n",
                response.success ? 1 : 0, response.status_code,
                response.protocol.c_str(), response.alpn.c_str(),
                response.error_message.c_str());
    service.Stop();
    return 0;
  }
  if (!http1_url.empty()) {
    net::NetworkService service;
    service.SetReuseConnections(false);
    if (!service.Start()) {
      std::fprintf(stderr, "service start failed\n");
      return 1;
    }
    net::HttpRequest request;
    request.url = http1_url;
    request.http_version = 1;
    request.browser_profile = "chrome";
    request.timeout_ms = 10000;
    const net::HttpResponse response = service.Execute(std::move(request));
    std::printf("[http1] success=%d status=%d protocol=%s error=%s\n",
                response.success ? 1 : 0, response.status_code,
                response.protocol.c_str(), response.error_message.c_str());
    service.Stop();
    return response.success ? 0 : 2;
  }
  if (!parse_file.empty()) {
    std::ifstream file(parse_file, std::ios::binary);
    if (!file) {
      std::fprintf(stderr, "cannot open %s\n", parse_file.c_str());
      return 1;
    }
    const std::string data((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    PrintHello("captured", data);
    return 0;
  }
  if (!parse_h2_file.empty()) {
    std::ifstream file(parse_h2_file, std::ios::binary);
    if (!file) {
      std::fprintf(stderr, "cannot open %s\n", parse_h2_file.c_str());
      return 1;
    }
    const std::string data((std::istreambuf_iterator<char>(file)),
                           std::istreambuf_iterator<char>());
    ParseH2Capture(data);
    return 0;
  }
  TestTlsPresets();
  TestH2Presets();
  return 0;
}
