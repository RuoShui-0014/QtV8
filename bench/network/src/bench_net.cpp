// NetworkService 基准客户端：同步 Execute（多线程）与异步在途（单线程）两种模式。
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <functional>
#include <string>
#include <thread>
#include <vector>

#include "bench_common.h"
#include "network/http.h"
#include "network/network_service.h"

namespace {

std::vector<std::string> g_urls;
int g_http_version = 1;

net::HttpRequest MakeRequest(const std::string& url, int timeout_ms, bool discard,
                             bool tls_session) {
  net::HttpRequest request;
  request.method = net::HttpMethod::kGet;
  request.url = url;
  request.timeout_ms = timeout_ms;
  // 关闭浏览器画像，避免 Chrome 默认请求头干扰纯传输性能对比。
  request.browser_profile = "none";
  request.http_version = g_http_version;
  request.user_agent.clear();
  request.send_default_user_agent = false;
  request.discard_body = discard;
  request.enable_tls_session_cache = tls_session;
  return request;
}

}  // namespace

int main(int argc, char** argv) {
  const BenchOptions options = ParseBenchOptions(argc, argv);
  g_http_version = BenchArgInt(argc, argv, "http-version", 1);
  const net::Url parsed = net::url_utils::Parse(options.url);
  if (parsed.host.empty()) {
    std::fprintf(stderr, "invalid url: %s\n", options.url.c_str());
    return 1;
  }

  net::NetworkService service;
  service.SetNetworkThreads(BenchArgInt(argc, argv, "net-threads", 1));
  service.SetReuseConnections(options.no_reuse == 0);
  if (!service.Start()) {
    std::fprintf(stderr, "network service start failed\n");
    return 1;
  }
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  const std::string urls_arg = BenchArgStr(argc, argv, "urls", "");
  if (!urls_arg.empty()) {
    size_t start = 0;
    while (start <= urls_arg.size()) {
      const size_t comma = urls_arg.find(',', start);
      const size_t end = comma == std::string::npos ? urls_arg.size() : comma;
      if (end > start) {
        g_urls.push_back(urls_arg.substr(start, end - start));
      }
      if (comma == std::string::npos) {
        break;
      }
      start = comma + 1;
    }
  }
  if (g_urls.empty()) {
    g_urls.push_back(options.url);
  }

  // 可选：测量 PostTask 往返（生产线程 -> 网络线程）的固定开销。
  const int post_count = BenchArgInt(argc, argv, "post", 0);
  if (post_count > 0) {
    std::vector<uint64_t> post_latencies(static_cast<size_t>(post_count));
    for (int i = 0; i < post_count; ++i) {
      std::atomic<bool> done{false};
      const uint64_t start = NowNs();
      service.PostTask([&done]() { done.store(true, std::memory_order_release); });
      while (!done.load(std::memory_order_acquire)) {
        _mm_pause();
      }
      post_latencies[static_cast<size_t>(i)] = NowNs() - start;
    }
    const LatencyStats post_stats = ComputeStats(std::move(post_latencies));
    PrintBenchResult("post-task", "roundtrip", 1, post_count,
                     static_cast<double>(post_stats.avg_ms * post_count) / 1000.0,
                     post_stats, 0);
    service.Stop();
    return 0;
  }

  // 预热：建立连接并让 DNS 缓存生效。
  for (const std::string& url : g_urls) {
    for (int i = 0; i < options.warmup; ++i) {
      net::HttpResponse response =
          service.Execute(MakeRequest(url, options.timeout, options.discard != 0,
                                      options.tls_session != 0));
      if (!response.success) {
        std::fprintf(stderr, "warmup failed: %s\n", response.error_message.c_str());
        service.Stop();
        return 1;
      }
    }
  }

  std::atomic<uint64_t> errors{0};
  std::vector<uint64_t> latencies(static_cast<size_t>(options.requests));

  if (options.inflight > 0) {
    // 异步模式：单生产者，维持 inflight 个在途请求（HTTP/1.1 连接池会自动扩容）。
    std::atomic<int> started{0};
    std::atomic<int> completed{0};
    std::atomic<bool> done{false};
    const int inflight =
        std::min(options.inflight, options.requests);

    std::function<void()> launch;
    launch = [&]() {
      const int index = started.fetch_add(1);
      if (index >= options.requests) {
        return;
      }
      const std::string& request_url =
          g_urls[static_cast<size_t>(index) % g_urls.size()];
      net::HttpRequest request =
          MakeRequest(request_url, options.timeout, options.discard != 0,
                      options.tls_session != 0);
      const uint64_t start = NowNs();
      request.onload = [&, index, start](const net::HttpResponse& response) {
        latencies[static_cast<size_t>(index)] = NowNs() - start;
        if (!response.success) {
          errors.fetch_add(1, std::memory_order_relaxed);
        }
        if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 ==
            options.requests) {
          done.store(true, std::memory_order_release);
        }
        launch();
      };
      request.onerror = [&, index, start](const std::string&) {
        latencies[static_cast<size_t>(index)] = NowNs() - start;
        errors.fetch_add(1, std::memory_order_relaxed);
        if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 ==
            options.requests) {
          done.store(true, std::memory_order_release);
        }
        launch();
      };
      request.ontimeout = [&, index, start]() {
        latencies[static_cast<size_t>(index)] = NowNs() - start;
        errors.fetch_add(1, std::memory_order_relaxed);
        if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 ==
            options.requests) {
          done.store(true, std::memory_order_release);
        }
        launch();
      };
      request.onabort = [&, index, start]() {
        latencies[static_cast<size_t>(index)] = NowNs() - start;
        errors.fetch_add(1, std::memory_order_relaxed);
        if (completed.fetch_add(1, std::memory_order_acq_rel) + 1 ==
            options.requests) {
          done.store(true, std::memory_order_release);
        }
        launch();
      };
      service.Send(std::move(request));
    };

    const uint64_t started_at = NowNs();
    for (int i = 0; i < inflight; ++i) {
      launch();
    }
    while (!done.load(std::memory_order_acquire)) {
      std::this_thread::sleep_for(std::chrono::microseconds(100));
    }
    const double seconds = static_cast<double>(NowNs() - started_at) / 1e9;
    const LatencyStats stats = ComputeStats(std::move(latencies));
    PrintBenchResult("net-service", "async", 1, options.requests, seconds, stats,
                     options.body);
    std::printf("  inflight=%d errors=%llu\n", inflight,
                static_cast<unsigned long long>(
                    errors.load(std::memory_order_relaxed)));
  } else {
    // 同步模式：每个线程串行 Execute。
    std::vector<std::vector<uint64_t>> thread_latencies(
        static_cast<size_t>(options.threads));
    const int per_thread = options.requests / options.threads;
    int remainder = options.requests % options.threads;
    std::atomic<int> ready{0};
    std::atomic<bool> go{false};

    std::vector<std::thread> workers;
    workers.reserve(static_cast<size_t>(options.threads));
    for (int t = 0; t < options.threads; ++t) {
      const int count = per_thread + (t < remainder ? 1 : 0);
      thread_latencies[static_cast<size_t>(t)].reserve(
          static_cast<size_t>(count));
      workers.emplace_back([&, t, count]() {
        ready.fetch_add(1);
        while (!go.load(std::memory_order_acquire)) {
          std::this_thread::yield();
        }
        auto& local = thread_latencies[static_cast<size_t>(t)];
        const std::string& fixed_url =
            g_urls[static_cast<size_t>(t) % g_urls.size()];
        for (int i = 0; i < count; ++i) {
          const uint64_t start = NowNs();
          const std::string& request_url =
              options.thread_affinity
                  ? fixed_url
                  : g_urls[static_cast<size_t>(i) % g_urls.size()];
          net::HttpResponse response = service.Execute(
              MakeRequest(request_url, options.timeout, options.discard != 0,
                          options.tls_session != 0));
          local.push_back(NowNs() - start);
          if (!response.success) {
            errors.fetch_add(1, std::memory_order_relaxed);
          }
        }
      });
    }
    while (ready.load() < options.threads) {
      std::this_thread::yield();
    }
    const uint64_t started_at = NowNs();
    go.store(true, std::memory_order_release);
    for (auto& worker : workers) {
      worker.join();
    }
    const double seconds = static_cast<double>(NowNs() - started_at) / 1e9;

    latencies.clear();
    for (auto& local : thread_latencies) {
      latencies.insert(latencies.end(), local.begin(), local.end());
    }
    const LatencyStats stats = ComputeStats(std::move(latencies));
    PrintBenchResult("net-service", "sync", options.threads, options.requests,
                     seconds, stats, options.body);
    std::printf("  errors=%llu\n",
                static_cast<unsigned long long>(
                    errors.load(std::memory_order_relaxed)));
  }

  service.Stop();
  const net::NetworkService::Stats stats = service.GetStats();
  std::printf(
      "  stats: h1_created=%llu h1_reused=%llu h2_created=%llu h2_reused=%llu "
      "tls_handshakes=%llu tls_resumed=%llu\n",
      static_cast<unsigned long long>(stats.h1_connections_created),
      static_cast<unsigned long long>(stats.h1_connections_reused),
      static_cast<unsigned long long>(stats.h2_connections_created),
      static_cast<unsigned long long>(stats.h2_connections_reused),
      static_cast<unsigned long long>(stats.tls_handshakes),
      static_cast<unsigned long long>(stats.tls_resumed));
  return errors.load() == 0 ? 0 : 2;
}
