// 网络层泄漏测试：重复执行相同的工作负载，逐阶段观察
//   1) 进程私有内存 / 工作集；
//   2) 项目代码 C++ 堆上仍然存活的块数与字节数（alloc_tracker）；
//   3) NetworkService 自身的请求统计（确认工作负载确实完成）。
//
// 判定方法：相同负载重复 N 个阶段后，如果 live block / live bytes 每阶段
// 近似线性增长（而不是第一个阶段后趋于平稳），就是泄漏；测试结束 Stop()
// 之后再统计一次，此时仍存活的请求相关分配可以认定为泄漏。
#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "alloc_tracker.h"
#include "bench_mem.h"
#include "network/http.h"
#include "network/network_service.h"

namespace {

struct Options {
  std::string url{"http://127.0.0.1:18080/"};
  std::string mode{"keepalive"};  // keepalive | noreuse | abort | timeout | refused | mixed
  int phases{5};
  int requests_per_phase{50000};
  int inflight{32};
  int threads{1};
  int timeout_ms{5000};
  int warmup{200};
  int idle_ms{400};
  int http_version{1};
  int network_threads{1};
  bool discard_body{false};
  bool stacks{false};
  bool force_noreuse{false};
  int top{15};
};

Options ParseOptions(int argc, char** argv) {
  Options options;
  for (int i = 1; i < argc; ++i) {
    const char* arg = argv[i];
    auto value = [&](const char* name) -> const char* {
      const size_t length = std::strlen(name);
      if (std::strncmp(arg, name, length) == 0 && arg[length] == '=') {
        return arg + length + 1;
      }
      return nullptr;
    };
    if (const char* v = value("--url")) {
      options.url = v;
    } else if (const char* v = value("--mode")) {
      options.mode = v;
    } else if (const char* v = value("--phases")) {
      options.phases = std::max(1, std::atoi(v));
    } else if (const char* v = value("--requests")) {
      options.requests_per_phase = std::max(1, std::atoi(v));
    } else if (const char* v = value("--inflight")) {
      options.inflight = std::max(1, std::atoi(v));
    } else if (const char* v = value("--threads")) {
      options.threads = std::max(1, std::atoi(v));
    } else if (const char* v = value("--timeout")) {
      options.timeout_ms = std::max(1, std::atoi(v));
    } else if (const char* v = value("--warmup")) {
      options.warmup = std::max(0, std::atoi(v));
    } else if (const char* v = value("--idle-ms")) {
      options.idle_ms = std::max(0, std::atoi(v));
    } else if (const char* v = value("--discard")) {
      options.discard_body = std::atoi(v) != 0;
    } else if (const char* v = value("--http-version")) {
      options.http_version = std::max(1, std::atoi(v));
    } else if (const char* v = value("--net-threads")) {
      options.network_threads = std::max(1, std::atoi(v));
    } else if (const char* v = value("--reuse")) {
      options.force_noreuse = std::atoi(v) == 0;
    } else if (std::strcmp(arg, "--stacks") == 0) {
      options.stacks = true;
    } else if (const char* v = value("--top")) {
      options.top = std::max(0, std::atoi(v));
    }
  }
  return options;
}

bool IsKeepAliveMode(const Options& options) {
  return options.mode == "keepalive" || options.mode == "mixed";
}

// 让一个阶段的请求全部完成；回调在 NetworkService 线程触发，这里只做计数
// 和投放下一批，不递归太深（每次回调最多投递一个请求）。
class Batch {
 public:
  Batch(net::NetworkService* service, const Options& options,
        const std::string& url, int requests, bool reuse)
      : service_{service},
        url_{url},
        requests_{requests},
        inflight_{options.inflight},
        timeout_ms_{options.timeout_ms},
        http_version_{options.http_version},
        discard_body_{options.discard_body} {
    if (!reuse) {
      requests_made_ = 0;
    }
  }

  void Run() {
    for (int i = 0; i < std::min(inflight_, requests_); ++i) {
      Launch();
    }
    std::unique_lock lock{mutex_};
    cv_.wait(lock, [this] { return finished_.load() >= requests_; });
  }

  // 一次性投递 N 个请求，然后取消所有 id（用于取消路径）。
  void RunThenCancel(int cancel_delay_ms) {
    auto_launch_.store(false);
    std::vector<net::NetworkService::RequestId> ids;
    ids.reserve(static_cast<size_t>(requests_));
    for (int i = 0; i < requests_; ++i) {
      const net::NetworkService::RequestId id = SendOne();
      if (id != 0) {
        ids.push_back(id);
      } else {
        Finish();
      }
    }
    if (cancel_delay_ms > 0) {
      std::this_thread::sleep_for(std::chrono::milliseconds(cancel_delay_ms));
    }
    for (const net::NetworkService::RequestId id : ids) {
      service_->Cancel(id);
    }
    std::unique_lock lock{mutex_};
    cv_.wait(lock, [this] { return finished_.load() >= requests_; });
  }

  int ok() const { return ok_.load(); }
  int failed() const { return failed_.load(); }
  int timed_out() const { return timed_out_.load(); }
  int aborted() const { return aborted_.load(); }

 private:
  net::NetworkService::RequestId SendOne() {
    net::HttpRequest request;
    request.method = net::HttpMethod::kGet;
    request.url = url_;
    request.timeout_ms = timeout_ms_;
    // 与 bench_net 一致：关掉浏览器画像，避免默认头干扰。
    request.browser_profile = "none";
    request.http_version = http_version_;
    request.send_default_user_agent = false;
    request.user_agent.clear();
    request.discard_body = discard_body_;

    request.onload = [this](const net::HttpResponse&) {
      ok_.fetch_add(1, std::memory_order_relaxed);
      Finish();
    };
    request.onerror = [this](const std::string&) {
      failed_.fetch_add(1, std::memory_order_relaxed);
      Finish();
    };
    request.ontimeout = [this]() {
      timed_out_.fetch_add(1, std::memory_order_relaxed);
      Finish();
    };
    request.onabort = [this]() {
      aborted_.fetch_add(1, std::memory_order_relaxed);
      Finish();
    };
    return service_->Send(std::move(request));
  }

  void Launch() {
    const int index = started_.fetch_add(1, std::memory_order_relaxed);
    if (index >= requests_) {
      return;
    }
    if (SendOne() == 0) {
      Finish();
    }
  }

  void Finish() {
    const int done = finished_.fetch_add(1, std::memory_order_acq_rel) + 1;
    if (done == requests_) {
      std::lock_guard lock{mutex_};
      cv_.notify_all();
      return;
    }
    if (auto_launch_.load(std::memory_order_relaxed)) {
      Launch();
    }
  }

  net::NetworkService* service_;
  std::string url_;
  int requests_;
  int inflight_;
  int timeout_ms_;
  int http_version_;
  bool discard_body_;
  int requests_made_{0};
  std::atomic<int> started_{0};
  std::atomic<int> finished_{0};
  std::atomic<int> ok_{0};
  std::atomic<int> failed_{0};
  std::atomic<int> timed_out_{0};
  std::atomic<int> aborted_{0};
  std::atomic<bool> auto_launch_{true};
  std::mutex mutex_;
  std::condition_variable cv_;
};

void PrintPhase(const Options& options, int phase, const char* mode,
                int requests, double seconds, const Batch& batch,
                const net::NetworkService::Stats& stats_before,
                const net::NetworkService::Stats& stats_after,
                uint64_t baseline_seq) {
  std::printf(
      "\n[phase %d/%d] mode=%s requests=%d time=%.2fs ok=%d failed=%d "
      "timeout=%d abort=%d\n",
      phase + 1, options.phases, mode, requests, seconds, batch.ok(),
      batch.failed(), batch.timed_out(), batch.aborted());
  std::printf(
      "  stats delta: started=%llu succeeded=%llu failed=%llu timeout=%llu "
      "abort=%llu\n",
      static_cast<unsigned long long>(stats_after.started - stats_before.started),
      static_cast<unsigned long long>(stats_after.succeeded -
                                      stats_before.succeeded),
      static_cast<unsigned long long>(stats_after.failed - stats_before.failed),
      static_cast<unsigned long long>(stats_after.timed_out -
                                      stats_before.timed_out),
      static_cast<unsigned long long>(stats_after.aborted -
                                      stats_before.aborted));
  leak::PrintMemUsage("mem");
  leak::PrintSummary("alloc", baseline_seq);
}

}  // namespace

int main(int argc, char** argv) {
  std::setvbuf(stdout, nullptr, _IONBF, 0);
  const Options options = ParseOptions(argc, argv);
  if (options.stacks) {
    leak::SetCaptureStacks(true);
  }

  std::printf("leak_net: url=%s mode=%s phases=%d requests/phase=%d inflight=%d\n",
              options.url.c_str(), options.mode.c_str(), options.phases,
              options.requests_per_phase, options.inflight);
  leak::PrintMemUsage("startup");
  const leak::Snapshot startup = leak::GetSnapshot();
  std::printf("  alloc startup: live_blocks=%llu live_bytes=%llu\n",
              static_cast<unsigned long long>(startup.live_blocks),
              static_cast<unsigned long long>(startup.live_bytes));

  net::NetworkService service;
  service.SetNetworkThreads(options.network_threads);
  service.SetReuseConnections(true);
  if (!service.Start()) {
    std::fprintf(stderr, "network service start failed\n");
    return 1;
  }
  service.SetReuseConnections(IsKeepAliveMode(options));
  std::this_thread::sleep_for(std::chrono::milliseconds(50));

  // 预热：建立连接、初始化 BoringSSL 等一次性缓存。
  // timeout/refused 场景的"预热"没有意义（必然失败/等待），跳过。
  const bool skip_warmup = options.mode == "timeout" || options.mode == "refused";
  if (options.warmup > 0 && !skip_warmup) {
    Batch warmup(&service, options, options.url, options.warmup,
                 IsKeepAliveMode(options));
    warmup.Run();
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
  }

  // 基线：从这里开始，所有仍然存活的分配都应该由后续请求产生。
  const uint64_t baseline = leak::GetSnapshot().seq;
  leak::SetExitBaseline(baseline);
  std::printf("\n=== baseline seq=%llu ===\n",
              static_cast<unsigned long long>(baseline));
  leak::PrintMemUsage("baseline");
  leak::PrintSummary("alloc-baseline", baseline);

  for (int phase = 0; phase < options.phases; ++phase) {
    const char* mode = options.mode.c_str();
    bool reuse = true;
    if (options.mode == "mixed") {
      switch (phase % 3) {
        case 0:
          mode = "keepalive";
          reuse = true;
          break;
        case 1:
          mode = "abort";
          reuse = true;
          break;
        default:
          mode = "refused";
          reuse = false;
          break;
      }
    }
    if (std::strcmp(mode, "noreuse") == 0 || std::strcmp(mode, "refused") == 0) {
      reuse = false;
    }
    if (std::strcmp(mode, "timeout") == 0) {
      reuse = false;
    }
    if (options.force_noreuse) {
      reuse = false;
    }
    service.SetReuseConnections(reuse);

    const net::NetworkService::Stats stats_before = service.GetStats();
    const auto started_at = std::chrono::steady_clock::now();

    if (std::strcmp(mode, "abort") == 0) {
      Batch batch(&service, options, options.url,
                  options.requests_per_phase, true);
      batch.RunThenCancel(20);
      const auto finished_at = std::chrono::steady_clock::now();
      std::this_thread::sleep_for(std::chrono::milliseconds(options.idle_ms));
      PrintPhase(options, phase, mode, options.requests_per_phase,
                 std::chrono::duration<double>(finished_at - started_at).count(),
                 batch, stats_before, service.GetStats(), baseline);
    } else {
      Batch batch(&service, options, options.url,
                  options.requests_per_phase, reuse);
      batch.Run();
      const auto finished_at = std::chrono::steady_clock::now();
      std::this_thread::sleep_for(std::chrono::milliseconds(options.idle_ms));
      PrintPhase(options, phase, mode, options.requests_per_phase,
                 std::chrono::duration<double>(finished_at - started_at).count(),
                 batch, stats_before, service.GetStats(), baseline);
    }
  }

  // 停止服务：所有请求、连接池、退役连接都应释放。此后仍然存活的基线后
  // 分配就是泄漏（或静态缓存，会由调用栈区分）。
  std::printf("\n=== stopping service ===\n");
  service.Stop();
  std::this_thread::sleep_for(std::chrono::milliseconds(300));
  leak::PrintMemUsage("after-stop");
  leak::PrintSummary("alloc-after-stop", baseline);
  leak::PrintLeaksSince(baseline, options.top);

  const net::NetworkService::Stats stats = service.GetStats();
  std::printf(
      "final stats: started=%llu succeeded=%llu failed=%llu timeout=%llu "
      "abort=%llu h1_created=%llu h1_reused=%llu h2_created=%llu "
      "tls_handshakes=%llu\n",
      static_cast<unsigned long long>(stats.started),
      static_cast<unsigned long long>(stats.succeeded),
      static_cast<unsigned long long>(stats.failed),
      static_cast<unsigned long long>(stats.timed_out),
      static_cast<unsigned long long>(stats.aborted),
      static_cast<unsigned long long>(stats.h1_connections_created),
      static_cast<unsigned long long>(stats.h1_connections_reused),
      static_cast<unsigned long long>(stats.h2_connections_created),
      static_cast<unsigned long long>(stats.tls_handshakes));
  return 0;
}
