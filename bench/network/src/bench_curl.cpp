// libcurl 基准客户端：每线程一个 easy handle，连接复用，同步请求。
#include <curl/curl.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>
#include <vector>

#include "bench_common.h"

namespace {

size_t WriteSink(char* /*data*/, size_t size, size_t count, void* /*user*/) {
  return size * count;
}

void Configure(CURL* handle, const std::string& url, bool no_reuse) {
  curl_easy_setopt(handle, CURLOPT_URL, url.c_str());
  curl_easy_setopt(handle, CURLOPT_WRITEFUNCTION, WriteSink);
  curl_easy_setopt(handle, CURLOPT_NOSIGNAL, 1L);
  curl_easy_setopt(handle, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
  curl_easy_setopt(handle, CURLOPT_TCP_NODELAY, 1L);
  curl_easy_setopt(handle, CURLOPT_TIMEOUT_MS, 20000L);
  curl_easy_setopt(handle, CURLOPT_CONNECTTIMEOUT_MS, 5000L);
  // 自签证书的本地 HTTPS 基准：关闭校验。
  curl_easy_setopt(handle, CURLOPT_SSL_VERIFYPEER, 0L);
  curl_easy_setopt(handle, CURLOPT_SSL_VERIFYHOST, 0L);
  if (no_reuse) {
    curl_easy_setopt(handle, CURLOPT_FORBID_REUSE, 1L);
    curl_easy_setopt(handle, CURLOPT_FRESH_CONNECT, 1L);
  }
}

bool Perform(CURL* handle) {
  const CURLcode result = curl_easy_perform(handle);
  if (result != CURLE_OK) {
    return false;
  }
  long status = 0;
  curl_easy_getinfo(handle, CURLINFO_RESPONSE_CODE, &status);
  return status == 200;
}

}  // namespace

int main(int argc, char** argv) {
  const BenchOptions options = ParseBenchOptions(argc, argv);
  curl_global_init(CURL_GLOBAL_DEFAULT);

  std::atomic<uint64_t> errors{0};
  std::vector<std::vector<uint64_t>> thread_latencies(
      static_cast<size_t>(options.threads));
  const int per_thread = options.requests / options.threads;
  const int remainder = options.requests % options.threads;
  std::atomic<int> ready{0};
  std::atomic<bool> go{false};

  std::vector<std::thread> workers;
  workers.reserve(static_cast<size_t>(options.threads));
  for (int t = 0; t < options.threads; ++t) {
    const int count = per_thread + (t < remainder ? 1 : 0);
    thread_latencies[static_cast<size_t>(t)].reserve(
        static_cast<size_t>(count));
    workers.emplace_back([&, t, count]() {
      CURL* handle = curl_easy_init();
      if (handle == nullptr) {
        errors.fetch_add(1);
        ready.fetch_add(1);
        return;
      }
      Configure(handle, options.url, options.no_reuse != 0);
      for (int i = 0; i < options.warmup; ++i) {
        Perform(handle);
      }
      ready.fetch_add(1);
      while (!go.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      auto& local = thread_latencies[static_cast<size_t>(t)];
      for (int i = 0; i < count; ++i) {
        const uint64_t start = NowNs();
        const bool ok = Perform(handle);
        local.push_back(NowNs() - start);
        if (!ok) {
          errors.fetch_add(1, std::memory_order_relaxed);
        }
      }
      curl_easy_cleanup(handle);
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

  std::vector<uint64_t> latencies;
  latencies.reserve(static_cast<size_t>(options.requests));
  for (auto& local : thread_latencies) {
    latencies.insert(latencies.end(), local.begin(), local.end());
  }
  const LatencyStats stats = ComputeStats(std::move(latencies));
  PrintBenchResult("libcurl", "sync", options.threads, options.requests, seconds,
                   stats, options.body);
  std::printf("  errors=%llu\n",
              static_cast<unsigned long long>(
                  errors.load(std::memory_order_relaxed)));

  curl_global_cleanup();
  return errors.load() == 0 ? 0 : 2;
}
