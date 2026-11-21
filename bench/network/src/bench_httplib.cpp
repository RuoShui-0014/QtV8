// cpp-httplib 基准客户端：每线程一个 Client，keep-alive 同步请求。
#include <atomic>
#include <chrono>
#include <cstdio>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "bench_common.h"
#include "httplib.h"

namespace {

std::unique_ptr<httplib::Client> MakeClient(const HttpUrlParts& parts) {
  auto client = std::make_unique<httplib::Client>(parts.host, parts.port);
  client->set_keep_alive(true);
  client->set_tcp_nodelay(true);
  client->set_read_timeout(20, 0);
  client->set_write_timeout(20, 0);
  client->set_follow_location(false);
  client->set_logger([](const httplib::Request&, const httplib::Response&) {});
  return client;
}

bool Perform(httplib::Client& client, const std::string& path) {
  auto response = client.Get(path);
  return response && response->status == 200;
}

}  // namespace

int main(int argc, char** argv) {
  const BenchOptions options = ParseBenchOptions(argc, argv);
  const HttpUrlParts parts = ParseHttpUrl(options.url);
  if (parts.host.empty()) {
    std::fprintf(stderr, "invalid url: %s\n", options.url.c_str());
    return 1;
  }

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
      auto client = MakeClient(parts);
      if (!client) {
        errors.fetch_add(1);
        ready.fetch_add(1);
        return;
      }
      for (int i = 0; i < options.warmup; ++i) {
        Perform(*client, parts.path);
      }
      ready.fetch_add(1);
      while (!go.load(std::memory_order_acquire)) {
        std::this_thread::yield();
      }
      auto& local = thread_latencies[static_cast<size_t>(t)];
      for (int i = 0; i < count; ++i) {
        const uint64_t start = NowNs();
        const bool ok = Perform(*client, parts.path);
        local.push_back(NowNs() - start);
        if (!ok) {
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

  std::vector<uint64_t> latencies;
  latencies.reserve(static_cast<size_t>(options.requests));
  for (auto& local : thread_latencies) {
    latencies.insert(latencies.end(), local.begin(), local.end());
  }
  const LatencyStats stats = ComputeStats(std::move(latencies));
  PrintBenchResult("cpp-httplib", "sync", options.threads, options.requests,
                   seconds, stats, options.body);
  std::printf("  errors=%llu\n",
              static_cast<unsigned long long>(
                  errors.load(std::memory_order_relaxed)));
  return errors.load() == 0 ? 0 : 2;
}
