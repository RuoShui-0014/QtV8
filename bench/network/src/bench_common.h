#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

struct BenchOptions {
  std::string url{"http://127.0.0.1:8080/"};
  int requests{5000};
  int threads{1};
  int inflight{0};  // >0: bench_net 使用异步在途模式
  int warmup{200};
  int body{2};
  int timeout{20000};
  int discard{0};
  int thread_affinity{0};
  int no_reuse{0};
  int tls_session{1};
};

struct HttpUrlParts {
  std::string host;
  int port{80};
  std::string path{"/"};
  bool tls{false};
};

inline HttpUrlParts ParseHttpUrl(const std::string& url) {
  HttpUrlParts parts;
  std::string rest = url;
  const size_t scheme = rest.find("://");
  if (scheme != std::string::npos) {
    parts.tls = rest.substr(0, scheme) == "https";
    rest = rest.substr(scheme + 3);
  }
  const size_t path_pos = rest.find('/');
  std::string authority = rest;
  if (path_pos != std::string::npos) {
    authority = rest.substr(0, path_pos);
    parts.path = rest.substr(path_pos);
  }
  const size_t colon = authority.rfind(':');
  if (colon != std::string::npos) {
    parts.host = authority.substr(0, colon);
    parts.port = std::atoi(authority.c_str() + colon + 1);
  } else {
    parts.host = authority;
    parts.port = parts.tls ? 443 : 80;
  }
  if (parts.port <= 0) {
    parts.port = parts.tls ? 443 : 80;
  }
  return parts;
}

inline int BenchArgInt(int argc, char** argv, const char* name, int fallback) {
  const std::string prefix = std::string("--") + name + "=";
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], prefix.c_str(), prefix.size()) == 0) {
      return std::atoi(argv[i] + prefix.size());
    }
  }
  return fallback;
}

inline std::string BenchArgStr(int argc, char** argv, const char* name,
                               const std::string& fallback) {
  const std::string prefix = std::string("--") + name + "=";
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], prefix.c_str(), prefix.size()) == 0) {
      return std::string(argv[i] + prefix.size());
    }
  }
  return fallback;
}

inline BenchOptions ParseBenchOptions(int argc, char** argv) {
  BenchOptions options;
  options.url = BenchArgStr(argc, argv, "url", options.url);
  options.requests = BenchArgInt(argc, argv, "requests", options.requests);
  options.threads = BenchArgInt(argc, argv, "threads", options.threads);
  options.inflight = BenchArgInt(argc, argv, "inflight", options.inflight);
  options.warmup = BenchArgInt(argc, argv, "warmup", options.warmup);
  options.body = BenchArgInt(argc, argv, "body", options.body);
  options.timeout = BenchArgInt(argc, argv, "timeout", options.timeout);
  options.discard = BenchArgInt(argc, argv, "discard", options.discard);
  options.thread_affinity =
      BenchArgInt(argc, argv, "thread-affinity", options.thread_affinity);
  options.no_reuse = BenchArgInt(argc, argv, "no-reuse", options.no_reuse);
  options.tls_session =
      BenchArgInt(argc, argv, "tls-session", options.tls_session);
  if (options.threads < 1) options.threads = 1;
  if (options.requests < 1) options.requests = 1;
  return options;
}

using BenchClock = std::chrono::steady_clock;

inline uint64_t NowNs() {
  return static_cast<uint64_t>(
      std::chrono::duration_cast<std::chrono::nanoseconds>(
          BenchClock::now().time_since_epoch())
          .count());
}

struct LatencyStats {
  double avg_ms{0};
  double p50_ms{0};
  double p95_ms{0};
  double p99_ms{0};
};

inline double PercentileMs(std::vector<uint64_t>& sorted_ns, double p) {
  if (sorted_ns.empty()) return 0.0;
  size_t index = static_cast<size_t>(p * sorted_ns.size());
  if (index >= sorted_ns.size()) index = sorted_ns.size() - 1;
  return static_cast<double>(sorted_ns[index]) / 1e6;
}

inline LatencyStats ComputeStats(std::vector<uint64_t> latencies_ns) {
  LatencyStats stats;
  if (latencies_ns.empty()) return stats;
  uint64_t sum = 0;
  for (uint64_t value : latencies_ns) sum += value;
  stats.avg_ms = static_cast<double>(sum) / latencies_ns.size() / 1e6;
  std::sort(latencies_ns.begin(), latencies_ns.end());
  stats.p50_ms = PercentileMs(latencies_ns, 0.50);
  stats.p95_ms = PercentileMs(latencies_ns, 0.95);
  stats.p99_ms = PercentileMs(latencies_ns, 0.99);
  return stats;
}

inline void PrintBenchResult(const char* library, const char* mode, int threads,
                             int requests, double seconds,
                             const LatencyStats& stats, int body) {
  const double rps = requests / seconds;
  const double mbps = rps * body / (1024.0 * 1024.0);
  std::printf(
      "%-12s %-8s threads=%-2d requests=%-6d time=%.3fs rps=%.0f "
      "bytes/s=%.1fMB avg=%.3fms p50=%.3fms p95=%.3fms p99=%.3fms\n",
      library, mode, threads, requests, seconds, rps, mbps, stats.avg_ms,
      stats.p50_ms, stats.p95_ms, stats.p99_ms);
  std::fflush(stdout);
}
