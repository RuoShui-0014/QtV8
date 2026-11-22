#include "network/network_service.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <functional>
#include <limits>
#include <memory>
#include <mutex>
#include <queue>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/hash_map.h"
#include "network/atomic_wait.h"
#include "network/browser_profile.h"
#include "network/content_decoder.h"
#include "network/h2_connection.h"
#include "network/http1_parser.h"
#include "network/quic_client.h"
#include "network/network_thread.h"
#include "network/proxy.h"
#include "network/tls_client.h"

namespace net {
namespace {

using Clock = std::chrono::steady_clock;

double MsSince(Clock::time_point start) {
  return std::chrono::duration<double, std::milli>(Clock::now() - start)
      .count();
}

std::string LowerAscii(std::string_view text) {
  std::string result(text);
  std::transform(result.begin(), result.end(), result.begin(), [](char c) {
    return static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  });
  return result;
}

bool IEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

bool StartsWithIgnoreCase(std::string_view text, std::string_view prefix) {
  if (text.size() < prefix.size()) {
    return false;
  }
  for (size_t i = 0; i < prefix.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(text[i])) !=
        std::tolower(static_cast<unsigned char>(prefix[i]))) {
      return false;
    }
  }
  return true;
}

// HTTP/1.1 线上头名大小写：Chrome 对普通头用 Title-Case（Host/User-Agent/
// Sec-Fetch-* ...），但 client hints 的 sec-ch-ua* 保持小写。
void AppendHttp1HeaderName(std::string* out, std::string_view name) {
  if (StartsWithIgnoreCase(name, "sec-ch-ua")) {
    out->append(name);
    return;
  }
  bool upper = true;
  for (char c : name) {
    if (c == '-') {
      out->push_back(c);
      upper = true;
      continue;
    }
    out->push_back(
        upper ? static_cast<char>(std::toupper(static_cast<unsigned char>(c)))
              : c);
    upper = false;
  }
}

// 分片亲和性：只哈希 scheme://authority，避免同源请求落到不同网络线程。
size_t OriginHash(std::string_view url) {
  const size_t scheme_end = url.find("://");
  const size_t start =
      scheme_end == std::string_view::npos ? 0 : scheme_end + 3;
  const size_t path = url.find('/', start);
  const std::string_view origin =
      url.substr(0, path == std::string_view::npos ? url.size() : path);
  return std::hash<std::string_view>{}(origin);
}

constexpr uint64_t kShardIdMask = (uint64_t{1} << 56) - 1;

void LowerInPlace(std::string* text) {
  for (char& c : *text) {
    if (c >= 'A' && c <= 'Z') {
      c = static_cast<char>(c - 'A' + 'a');
    }
  }
}

bool HasHeader(const std::vector<std::pair<std::string, std::string>>& headers,
               std::string_view name) {
  for (const auto& [key, value] : headers) {
    if (IEquals(key, name)) {
      return true;
    }
  }
  return false;
}

const std::string* FindHeader(
    const std::vector<std::pair<std::string, std::string>>& headers,
    std::string_view name) {
  for (const auto& [key, value] : headers) {
    if (IEquals(key, name)) {
      return &value;
    }
  }
  return nullptr;
}

uint16_t EffectivePort(const Url& url) {
  if (url.port != 0) {
    return url.port;
  }
  return url.scheme == "https" ? 443 : 80;
}

std::string HostHeader(const Url& url) {
  const uint16_t port = EffectivePort(url);
  const bool is_default = (url.scheme == "https" && port == 443) ||
                          (url.scheme == "http" && port == 80);
  std::string host = url.host;
  // IPv6 字面量需要方括号。
  if (host.find(':') != std::string::npos &&
      (host.empty() || host.front() != '[')) {
    host = "[" + host + "]";
  }
  if (!is_default) {
    host += ':';
    host += std::to_string(port);
  }
  return host;
}

std::string RequestTarget(const Url& url) {
  std::string target = url.path.empty() ? "/" : url.path;
  if (!url.query.empty()) {
    target += '?';
    target += url.query;
  }
  return target;
}

bool IsRedirectStatus(int32_t status) {
  return status == 301 || status == 302 || status == 303 || status == 307 ||
         status == 308;
}

std::string OriginOf(const Url& url) {
  std::string origin = url.scheme + "://" + url.host;
  const uint16_t port = EffectivePort(url);
  const bool is_default = (url.scheme == "https" && port == 443) ||
                          (url.scheme == "http" && port == 80);
  if (!is_default) {
    origin += ':';
    origin += std::to_string(port);
  }
  return origin;
}

// 把 Location 解析成绝对 URL。
std::string ResolveLocation(const Url& base, std::string_view location) {
  const std::string lower = LowerAscii(location.substr(0, 8));
  if (lower.rfind("http://", 0) == 0 || lower.rfind("https://", 0) == 0) {
    return std::string(location);
  }
  if (location.size() >= 2 && location[0] == '/' && location[1] == '/') {
    return base.scheme + ":" + std::string(location);
  }
  if (!location.empty() && location[0] == '/') {
    return OriginOf(base) + std::string(location);
  }
  if (location.empty()) {
    return base.full;
  }
  std::string path = base.path.empty() ? "/" : base.path;
  const size_t slash = path.rfind('/');
  path = (slash == std::string::npos) ? "/" : path.substr(0, slash + 1);
  return OriginOf(base) + path + std::string(location);
}

std::string MethodOf(const HttpRequest& request) {
  if (!request.method_string.empty()) {
    return request.method_string;
  }
  return std::string(HttpMethodToString(request.method));
}

}  // namespace

struct RequestContext;  // 见下文

// ===========================================================================
// H2Entry —— 池化的 HTTP/2 连接（transport + 多路复用连接）
// ===========================================================================
struct H2Entry {
  std::string key;
  std::unique_ptr<TlsClient> client;
  std::shared_ptr<H2Connection> connection;
  // 正在建立连接：后续请求排队等它建好后一起发（避免连接风暴）。
  bool connecting{false};
  std::vector<std::shared_ptr<RequestContext>> waiting;
  bool closing{false};
  Clock::time_point last_used{};
};

// ===========================================================================
// RequestContext
// ===========================================================================
struct RequestContext : public std::enable_shared_from_this<RequestContext> {
  enum class Phase {
    kIdle = 0,
    kConnecting,
    kActive,
    kRedirect,  // 正在为跳转关闭旧连接
    kClosing,   // 请求已结束，等待 transport 关闭
  };

  uint64_t id{0};
  HttpRequest request;
  Url url;
  const BrowserProfile* profile{nullptr};
  const TlsFingerprint* tls{nullptr};
  const H2Fingerprint* h2{nullptr};
  int32_t redirect_count{0};
  std::string redirect_url;
  ProxyConfig proxy;
  bool proxy_tunnel{false};    // 需要先建立隧道（SOCKS5 / HTTP CONNECT）
  bool proxy_absolute{false};  // http 目标 + http 代理：请求行用 absolute-form
  // 连接池 key（StartAttempt 时计算一次，避免每次复用/归还都重新拼）。
  std::string pool_key;
  std::string h2_pool_key;
  std::string quic_pool_key;

  std::unique_ptr<TlsClient> client;
  // HTTP/3（QUIC）：连接由 quic_pool 持有，同一个连接可并发承载多个流；
  // quic_request 是当前请求在该连接上的 id。
  std::shared_ptr<QuicClient> quic;
  uint64_t quic_request{0};
  bool quic_resume_retried{false};
  // HTTP/2 走共享连接池：entry 持有 transport + 多路复用连接。
  std::shared_ptr<H2Entry> h2_entry;
  uint32_t h2_stream{0};
  std::unique_ptr<Http1Parser> http1;
  std::unique_ptr<ContentDecoder> decoder;
  std::vector<std::pair<std::string, std::string>> headers;

  ResponseStartInfo start_info;
  HttpResponse response;
  // 请求超时截止时间（Clock 纪元）；只有 >0 的 timeout_ms 才会设置。
  Clock::time_point deadline{};
  Clock::time_point started_at;
  Clock::time_point attempt_started_at;

  Phase phase{Phase::kIdle};
  bool finished{false};
  bool headers_delivered{false};
  bool redirect_pending{false};
  bool close_requested{false};
  bool transport_closed{false};
  bool reused_connection{false};
  bool retried{false};
};

// ===========================================================================
// NetworkService::Impl
// ===========================================================================
struct NetworkService::Impl {
  NetworkThread thread;
  std::atomic<uint64_t> next_id{1};
  std::atomic<uint64_t> started_count{0};
  std::atomic<uint64_t> succeeded_count{0};
  std::atomic<uint64_t> failed_count{0};
  std::atomic<uint64_t> timed_out_count{0};
  std::atomic<uint64_t> aborted_count{0};
  std::atomic<uint64_t> h2_created_count{0};
  std::atomic<uint64_t> h2_reused_count{0};
  std::atomic<uint64_t> h1_created_count{0};
  std::atomic<uint64_t> h1_reused_count{0};
  std::atomic<uint64_t> quic_created_count{0};
  std::atomic<uint64_t> quic_reused_count{0};
  std::atomic<uint64_t> tls_handshake_count{0};
  std::atomic<uint64_t> tls_resumed_count{0};
  std::atomic<bool> reuse_connections{true};

  // 请求超时统一用最小堆管理，由一个 10ms 的周期任务统一扫描：
  // 避免每个请求注册/取消一次 uv timer（高频请求下这是可观的开销）。
  std::priority_queue<std::pair<Clock::time_point, uint64_t>,
                      std::vector<std::pair<Clock::time_point, uint64_t>>,
                      std::greater<>>
      timeout_heap;
  bool timeout_tick_armed{false};

  // 解析器对象池：keep-alive 热路径不再每请求 new/delete 一个 Http1Parser。
  std::vector<std::unique_ptr<Http1Parser>> parser_pool;
  static constexpr size_t kMaxParserPool = 128;

  // 以下容器只在服务线程访问（Stop() 在 join 之后清理）。
  base::FlatHashMap<uint64_t, std::shared_ptr<RequestContext>> requests;
  Clock::time_point last_purge{Clock::time_point::min()};
  base::FlatHashMap<uint64_t, std::shared_ptr<RequestContext>> closing;
  bool stopping{false};

  // HTTP/1.1 keep-alive 连接池（只在服务线程访问）。
  struct IdleConnection {
    std::unique_ptr<TlsClient> client;
    Clock::time_point idle_since{};
  };
  base::FlatHashMap<std::string, std::vector<std::shared_ptr<IdleConnection>>>
      idle_pool;
  // 已退役、等待 uv 关闭完成的连接（不能在 close 回调返回前析构）。
  std::vector<std::unique_ptr<TlsClient>> retired_clients;

  // HTTP/2 连接池（一条连接多路复用多个请求）与退役表。
  base::FlatHashMap<std::string, std::shared_ptr<H2Entry>> h2_pool;
  std::vector<std::shared_ptr<H2Entry>> retired_h2_entries;
  // HTTP/3 连接池：同源顺序请求复用同一条 QUIC 连接；连接空闲超时后由
  // lsquic 关闭，on_closed 回调负责从池中移除。
  base::FlatHashMap<std::string, std::shared_ptr<QuicClient>> quic_pool;
  // 单 origin 的空闲连接上限。低于并发请求数时会在高并发下反复淘汰/新建连接
  // （TLS 握手 + 端口压力），因此给足余量；空闲连接仍受 60s 超时回收。
  static constexpr size_t kMaxIdlePerOrigin = 256;
  static constexpr int kIdleTimeoutSeconds = 60;
  static constexpr uint64_t kTimeoutTickMs = 10;

  // 自定义浏览器画像（可跨线程注册，服务线程读取）。
  struct CustomProfile {
    TlsFingerprint tls;
    H2Fingerprint h2;
    BrowserProfile profile;
  };
  std::mutex profile_mutex;
  base::FlatHashMap<std::string, std::unique_ptr<CustomProfile>>
      custom_profiles;

  // 多网络线程分片：shards 是独立启动的 NetworkService（各自一个 NetworkThread
  // 与连接池）；按 origin 哈希把请求固定到一个分片，保留同源连接复用。
  std::vector<std::unique_ptr<NetworkService>> shards;
  int network_threads{1};
  // 已注册画像的重放函数：Start() 创建分片时应用到每个子服务。
  std::vector<std::function<void(NetworkService&)>> profile_registrations;
  void EnsureShards();

  bool Start();
  void Stop();
  RequestId Send(HttpRequest request);
  bool Cancel(RequestId id);
  bool RegisterBrowserProfile(
      std::string name,
      const TlsFingerprint& tls,
      const H2Fingerprint& h2,
      std::string user_agent,
      std::vector<std::pair<std::string, std::string>> headers);
  const BrowserProfile* FindProfile(std::string_view name);

  void ShutdownAll();

  // 请求生命周期（服务线程）
  void BeginRequest(const std::shared_ptr<RequestContext>& context);
  void StartAttempt(const std::shared_ptr<RequestContext>& context);
  void BuildHeaders(const std::shared_ptr<RequestContext>& context);
  void StartHttp1(const std::shared_ptr<RequestContext>& context);
  void StartHttp2(const std::shared_ptr<RequestContext>& context);
  void StartQuic(const std::shared_ptr<RequestContext>& context);
  void FinishQuic(const std::shared_ptr<RequestContext>& context,
                  int error,
                  const std::string& message);

  // 连接池
  std::string PoolKey(const RequestContext& context) const;
  std::unique_ptr<TlsClient> TakeIdleConnection(const std::string& key);
  bool ReturnToPool(const std::shared_ptr<RequestContext>& context);
  void PurgeIdleConnections();
  // 关闭并暂存连接，等 uv close 回调结束后再释放。
  void RetireIdleClient(std::unique_ptr<TlsClient> client);
  void PurgeRetiredClients();

  // HTTP/2 连接池
  std::shared_ptr<H2Entry> TakeH2Entry(const std::string& key);
  void StartH2OnEntry(const std::shared_ptr<RequestContext>& context,
                      const std::shared_ptr<H2Entry>& entry);
  void OnH2EntryClosed(const std::shared_ptr<H2Entry>& entry,
                       const std::string& error);
  void RemoveH2Entry(const std::shared_ptr<H2Entry>& entry);
  void RetireH2Entry(const std::shared_ptr<H2Entry>& entry);
  void PurgeH2Entries();
  void PurgeRetiredH2Entries();
  void DrainH2Waiting(const std::shared_ptr<H2Entry>& entry);
  // 按值传：FinishError 回调可能重置 context->h2_entry，引用会悬空。
  void FailH2Entry(std::shared_ptr<H2Entry> entry, const std::string& reason);
  // 连接最终没有走 h2（ALPN 协商为 http/1.1）或建立过程中被取消时，清掉
  // connecting 占位条目并让排队请求重新发起，避免它们永远等一个死占位。
  void AbandonH2Placeholder(const std::shared_ptr<RequestContext>& context,
                            bool disable_http2_for_waiting);

  void OnConnected(const std::shared_ptr<RequestContext>& context,
                   int status,
                   const std::string& error);
  void OnData(const std::shared_ptr<RequestContext>& context,
              const char* data,
              size_t size);
  void OnClosed(const std::shared_ptr<RequestContext>& context,
                const std::string& error);

  void OnResponseHead(const std::shared_ptr<RequestContext>& context,
                      ResponseStartInfo info);
  bool MaybeFollowRedirect(const std::shared_ptr<RequestContext>& context,
                           int32_t status,
                           const std::string& location);
  void ProcessBody(const std::shared_ptr<RequestContext>& context,
                   std::string chunk);
  void FinishSuccess(const std::shared_ptr<RequestContext>& context);
  void FinishError(const std::shared_ptr<RequestContext>& context,
                   std::string message,
                   bool aborted,
                   bool timed_out);
  void OnTimeout(const std::shared_ptr<RequestContext>& context);
  void CloseTransport(const std::shared_ptr<RequestContext>& context,
                      RequestContext::Phase next_phase);
  void CancelQuicRequest(const std::shared_ptr<RequestContext>& context);
  void RemoveContext(const std::shared_ptr<RequestContext>& context);
  void ScheduleTimeout(const std::shared_ptr<RequestContext>& context);
  void OnTimeoutTick();
  std::unique_ptr<Http1Parser> AcquireParser(bool expect_no_body);
  void ReleaseParser(std::unique_ptr<Http1Parser> parser);
};

bool NetworkService::Impl::Start() {
  EnsureShards();
  bool ok = thread.Start();
  for (auto& shard : shards) {
    ok = shard->Start() && ok;
  }
  return ok;
}

void NetworkService::Impl::EnsureShards() {
  if (network_threads <= 1) {
    shards.clear();
    return;
  }
  if (!shards.empty()) {
    return;  // 已经创建（重启时复用）
  }
  shards.reserve(static_cast<size_t>(network_threads - 1));
  for (int i = 1; i < network_threads; ++i) {
    auto shard = std::make_unique<NetworkService>();
    shard->impl_->network_threads = 1;
    shard->impl_->reuse_connections.store(
        reuse_connections.load(std::memory_order_relaxed),
        std::memory_order_relaxed);
    for (auto& registration : profile_registrations) {
      registration(*shard);
    }
    shards.push_back(std::move(shard));
  }
}

void NetworkService::Impl::Stop() {
  for (auto& shard : shards) {
    shard->Stop();
  }
  if (!thread.IsRunning()) {
    requests.clear();
    closing.clear();
    idle_pool.clear();
    retired_clients.clear();
    h2_pool.clear();
    retired_h2_entries.clear();
    quic_pool.clear();
    return;
  }
  thread.PostTask([this]() { ShutdownAll(); });
  thread.Stop();
  requests.clear();
  closing.clear();
  idle_pool.clear();
  // 事件循环已停止、uv close 回调都已执行，可以安全释放退役连接。
  retired_clients.clear();
  h2_pool.clear();
  retired_h2_entries.clear();
  quic_pool.clear();
  stopping = false;
}

void NetworkService::Impl::ShutdownAll() {
  stopping = true;
  // 空闲连接先发起关闭，等 close 回调结束后再释放（见 retired_clients）。
  for (auto& [key, list] : idle_pool) {
    for (auto& entry : list) {
      RetireIdleClient(std::move(entry->client));
    }
  }
  idle_pool.clear();
  for (auto& [key, entry] : h2_pool) {
    if (entry->closing) {
      continue;
    }
    if (entry->connecting) {
      entry->closing = true;
      entry->waiting.clear();
      continue;
    }
    entry->closing = true;
    if (entry->connection != nullptr) {
      entry->connection->Shutdown("网络服务已停止");
    }
    if (entry->client != nullptr) {
      entry->client->Detach();
      entry->client->Close();
    }
    retired_h2_entries.push_back(entry);
  }
  h2_pool.clear();
  for (auto& [key, client] : quic_pool) {
    client->Close();
  }
  quic_pool.clear();
  std::vector<std::shared_ptr<RequestContext>> pending;
  pending.reserve(requests.size());
  for (auto& [id, context] : requests) {
    pending.push_back(context);
  }
  for (const auto& context : pending) {
    if (context->finished) {
      continue;
    }
    context->finished = true;
    if (context->request.onerror) {
      context->request.onerror("网络服务已停止");
    }
    if (context->request.onloadend) {
      context->request.onloadend();
    }
    failed_count.fetch_add(1, std::memory_order_relaxed);
    if (context->quic != nullptr) {
      context->quic->Close();
      context->quic.reset();
    }
    if (context->client) {
      context->phase = RequestContext::Phase::kClosing;
      context->client->Close();
      closing[context->id] = context;
    }
    requests.erase(context->id);
  }
}

NetworkService::RequestId NetworkService::Impl::Send(HttpRequest request) {
  if (!thread.IsRunning() || stopping) {
    return 0;
  }
  auto context = std::make_shared<RequestContext>();
  context->id = next_id.fetch_add(1, std::memory_order_relaxed);
  context->request = std::move(request);
  context->started_at = Clock::now();
  started_count.fetch_add(1, std::memory_order_relaxed);
  thread.PostTask([this, context]() { BeginRequest(context); });
  return context->id;
}

bool NetworkService::Impl::Cancel(RequestId id) {
  if (!thread.IsRunning()) {
    return false;
  }
  thread.PostTask([this, id]() {
    auto it = requests.find(id);
    if (it == requests.end()) {
      return;
    }
    auto context = it->second;
    if (context->finished) {
      return;
    }
    FinishError(context, "请求已取消", /*aborted=*/true, /*timed_out=*/false);
  });
  return true;
}

bool NetworkService::Impl::RegisterBrowserProfile(
    std::string name,
    const TlsFingerprint& tls,
    const H2Fingerprint& h2,
    std::string user_agent,
    std::vector<std::pair<std::string, std::string>> headers) {
  if (name.empty()) {
    return false;
  }
  auto custom = std::make_unique<CustomProfile>();
  custom->tls = tls;
  custom->h2 = h2;
  custom->profile.name = name;
  custom->profile.tls = &custom->tls;
  custom->profile.h2 = &custom->h2;
  custom->profile.user_agent = std::move(user_agent);
  custom->profile.headers = std::move(headers);
  {
    std::lock_guard<std::mutex> lock(profile_mutex);
    custom_profiles[LowerAscii(name)] = std::move(custom);
  }
  return true;
}

const BrowserProfile* NetworkService::Impl::FindProfile(std::string_view name) {
  const std::string lower = LowerAscii(name);
  {
    std::lock_guard<std::mutex> lock(profile_mutex);
    auto it = custom_profiles.find(lower);
    if (it != custom_profiles.end()) {
      return &it->second->profile;
    }
  }
  return browser_profiles::Find(name);
}

// ---------------------------------------------------------------------------
// HTTP/1.1 keep-alive 连接池
// ---------------------------------------------------------------------------
std::string NetworkService::Impl::PoolKey(const RequestContext& context) const {
  // 热路径：不产生临时小写字符串、端口用 to_chars，减少每次 attempt 的分配。
  std::string key;
  key.reserve(context.url.scheme.size() + context.url.host.size() +
              context.request.ca_file.size() + context.request.ca_path.size() +
              64);
  key += context.url.scheme;
  key += "://";
  for (char c : context.url.host) {
    key += (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
  }
  key += ':';
  char port_buffer[8];
  const auto port_result =
      std::to_chars(port_buffer, port_buffer + sizeof(port_buffer),
                    EffectivePort(context.url));
  key.append(port_buffer, port_result.ptr);
  key += '|';
  if (context.profile != nullptr) {
    key += context.profile->name;
  }
  key += '|';
  if (context.tls != nullptr) {
    key += context.tls->name;
  }
  key += '|';
  key += context.proxy.ToKey();
  key += '|';
  key += context.request.verify_ssl ? '1' : '0';
  if (context.request.verify_ssl) {
    key += '|';
    key += context.request.ca_file;
    key += '|';
    key += context.request.ca_path;
  }
  return key;
}

std::unique_ptr<TlsClient> NetworkService::Impl::TakeIdleConnection(
    const std::string& key) {
  auto it = idle_pool.find(key);
  if (it == idle_pool.end()) {
    return nullptr;
  }
  auto& list = it->second;
  while (!list.empty()) {
    auto entry = list.back();
    list.pop_back();
    if (entry->client != nullptr && entry->client->connected()) {
      std::unique_ptr<TlsClient> client = std::move(entry->client);
      if (list.empty()) {
        idle_pool.erase(it);
      }
      return client;
    }
    RetireIdleClient(std::move(entry->client));
  }
  idle_pool.erase(it);
  return nullptr;
}

bool NetworkService::Impl::ReturnToPool(
    const std::shared_ptr<RequestContext>& context) {
  if (context->client == nullptr || !context->client->connected()) {
    return false;
  }
  if (context->http1 == nullptr) {
    return false;  // HTTP/2 连接暂不复用
  }
  if (context->http1->head().ShouldClose()) {
    return false;
  }
  if (context->response.status_code == 101) {
    return false;
  }
  auto entry = std::make_shared<IdleConnection>();
  context->client->Detach();
  entry->client = std::move(context->client);
  entry->idle_since = Clock::now();
  auto& list = idle_pool[context->pool_key];
  if (list.size() >= kMaxIdlePerOrigin) {
    RetireIdleClient(std::move(list.front()->client));
    list.erase(list.begin());
  }
  list.push_back(std::move(entry));
  // 连接已交给连接池，上下文里没有 transport，可以安全地同步移除。
  RemoveContext(context);
  return true;
}

void NetworkService::Impl::PurgeIdleConnections() {
  const Clock::time_point now = Clock::now();
  for (auto it = idle_pool.begin(); it != idle_pool.end();) {
    auto& list = it->second;
    for (auto entry = list.begin(); entry != list.end();) {
      const bool expired = now - (*entry)->idle_since >
                           std::chrono::seconds(kIdleTimeoutSeconds);
      const bool dead =
          (*entry)->client == nullptr || !(*entry)->client->connected();
      if (expired || dead) {
        RetireIdleClient(std::move((*entry)->client));
        entry = list.erase(entry);
      } else {
        ++entry;
      }
    }
    if (list.empty()) {
      // absl::flat_hash_map::erase(iterator) 返回 void，不能写 it = erase(it)。
      const auto to_erase = it++;
      idle_pool.erase(to_erase);
    } else {
      ++it;
    }
  }
  PurgeRetiredClients();
}

void NetworkService::Impl::RetireIdleClient(std::unique_ptr<TlsClient> client) {
  if (client == nullptr) {
    return;
  }
  client->Detach();
  client->Close();
  retired_clients.push_back(std::move(client));
}

void NetworkService::Impl::PurgeRetiredClients() {
  for (auto it = retired_clients.begin(); it != retired_clients.end();) {
    if ((*it)->close_finished()) {
      it = retired_clients.erase(it);
    } else {
      ++it;
    }
  }
}

// ---------------------------------------------------------------------------
// 启动一次请求
// ---------------------------------------------------------------------------
void NetworkService::Impl::BeginRequest(
    const std::shared_ptr<RequestContext>& context) {
  if (stopping || context->finished) {
    return;
  }
  requests[context->id] = context;

  context->proxy = ProxyConfig{};
  if (!context->request.proxy.empty()) {
    std::string proxy_error;
    if (!ParseProxy(context->request.proxy, &context->proxy, &proxy_error)) {
      FinishError(context, "代理配置错误: " + proxy_error, false, false);
      return;
    }
  }

  // 选择浏览器画像 / 指纹。
  const std::string& profile_name = context->request.browser_profile;
  const bool explicitly_disabled =
      profile_name == "none" || profile_name == "default";
  if (!explicitly_disabled) {
    if (!profile_name.empty()) {
      context->profile = FindProfile(profile_name);
    } else if (!context->request.tls_profile.empty()) {
      // 只指定了指纹名称：按同名的 TLS/H2 指纹组合。
      const TlsFingerprint* tls =
          tls_fingerprints::Find(context->request.tls_profile);
      if (tls != nullptr) {
        context->tls = tls;
        context->h2 = h2_fingerprints::Find(tls->name);
        if (context->h2 == nullptr) {
          context->h2 = h2_fingerprints::Find(context->request.tls_profile);
        }
      }
    } else if (context->request.tls_fingerprint_id != 0) {
      context->tls =
          tls_fingerprints::FindById(context->request.tls_fingerprint_id);
      context->h2 =
          h2_fingerprints::FindById(context->request.tls_fingerprint_id);
    } else {
      // 默认模拟 Chrome。
      context->profile = &browser_profiles::Chrome();
    }
  }
  if (context->profile != nullptr) {
    context->tls = context->profile->tls;
    context->h2 = context->profile->h2;
  }
  if (context->tls == nullptr) {
    context->tls = &tls_fingerprints::Chrome();
  }
  if (context->h2 == nullptr) {
    context->h2 = &h2_fingerprints::Chrome();
  }

  StartAttempt(context);
}

void NetworkService::Impl::StartAttempt(
    const std::shared_ptr<RequestContext>& context) {
  context->url = url_utils::Parse(context->request.url);
  context->response = HttpResponse{};
  // effective_url 记录"最终实际请求的地址"（含跳转后的目标）。
  context->response.effective_url = context->url.full;
  context->response.protocol.clear();
  context->response.redirect_count = context->redirect_count;
  context->response.h2_fingerprint =
      context->h2 != nullptr ? context->h2->ToAkamaiString() : std::string();
  context->headers.clear();
  context->decoder.reset();
  ReleaseParser(std::move(context->http1));
  context->http1.reset();
  context->h2_entry.reset();
  context->h2_stream = 0;
  CancelQuicRequest(context);
  context->phase = RequestContext::Phase::kConnecting;
  context->attempt_started_at = Clock::now();
  context->redirect_pending = false;
  context->headers_delivered = false;
  context->close_requested = false;
  context->transport_closed = false;
  context->reused_connection = false;

  if (context->url.host.empty() ||
      (context->url.scheme != "http" && context->url.scheme != "https")) {
    FinishError(context, "不支持的 URL: " + context->request.url, false, false);
    return;
  }

  const bool https_target = context->url.scheme == "https";
  context->proxy_tunnel =
      context->proxy.type == ProxyConfig::Type::kSocks5 ||
      (context->proxy.type == ProxyConfig::Type::kHttp && https_target);
  context->proxy_absolute =
      context->proxy.type == ProxyConfig::Type::kHttp && !https_target;

  ScheduleTimeout(context);

  BuildHeaders(context);

  // 连接池 key 只依赖 URL/画像/证书配置，每次 attempt 计算一次即可。
  context->pool_key = PoolKey(*context);
  context->h2_pool_key = "h2|" + context->pool_key;
  context->quic_pool_key = "h3|" + context->pool_key;

  if (context->request.http_version == 3 || context->request.enable_http3) {
    if (!https_target) {
      FinishError(context, "HTTP/3 需要 https URL", false, false);
      return;
    }
    if (context->proxy.enabled() &&
        context->proxy.type != ProxyConfig::Type::kSocks5) {
      FinishError(context, "HTTP/3 仅支持 SOCKS5 UDP 代理", false, false);
      return;
    }
    StartQuic(context);
    return;
  }

  if (reuse_connections.load(std::memory_order_relaxed)) {
    // 清理过期连接是 O(pool) 的，限频到 500ms，避免每请求扫描。
    const Clock::time_point now = Clock::now();
    if (now - last_purge >= std::chrono::milliseconds(500)) {
      last_purge = now;
      PurgeH2Entries();
      PurgeIdleConnections();
    }
    // HTTP/2：同源已有/正在建立的连接直接挂上去（多路复用）。
    if (context->url.scheme == "https" && context->request.enable_http2 &&
        context->request.http_version != 1 && context->h2 != nullptr) {
      const std::string& key = context->h2_pool_key;
      auto entry = TakeH2Entry(key);
      if (entry != nullptr) {
        context->reused_connection = true;
        h2_reused_count.fetch_add(1, std::memory_order_relaxed);
        context->phase = RequestContext::Phase::kActive;
        context->response.namelookup_time_ms = 0.0;
        context->response.connect_time_ms = 0.0;
        context->response.tls_time_ms = 0.0;
        context->response.alpn = "h2";
        context->response.tls_ja3 = entry->client->ja3();
        StartH2OnEntry(context, entry);
        return;
      }
      // 已有连接正在建：排队等它完成，避免同一来源并发建多条连接。
      auto pending = h2_pool.find(key);
      if (pending != h2_pool.end() && pending->second->connecting) {
        auto entry = pending->second;
        h2_reused_count.fetch_add(1, std::memory_order_relaxed);
        entry->waiting.push_back(context);
        context->h2_entry = entry;
        context->phase = RequestContext::Phase::kConnecting;
        context->response.alpn = "h2";
        return;
      }
      // 占位：先登记 connecting 条目，等 TLS 建好后统一放行排队请求。
      auto placeholder = std::make_shared<H2Entry>();
      placeholder->key = key;
      placeholder->connecting = true;
      placeholder->last_used = Clock::now();
      placeholder->waiting.push_back(context);
      h2_pool[key] = placeholder;
      context->h2_entry = placeholder;
      context->phase = RequestContext::Phase::kConnecting;
      context->response.alpn = "h2";
    }
    // 其次复用同源的 HTTP/1.1 keep-alive 连接。
  }
  std::unique_ptr<TlsClient> reused = TakeIdleConnection(context->pool_key);
  if (reused != nullptr) {
    context->client = std::move(reused);
    context->reused_connection = true;
    h1_reused_count.fetch_add(1, std::memory_order_relaxed);
    context->phase = RequestContext::Phase::kActive;
    context->response.alpn = context->client->alpn();
    std::weak_ptr<RequestContext> reuse_weak = context;
    const bool attached = context->client->Attach(
        [this, reuse_weak](const char* data, size_t size) {
          if (auto locked = reuse_weak.lock()) {
            OnData(locked, data, size);
          }
        },
        [this, reuse_weak](const std::string& error) {
          if (auto locked = reuse_weak.lock()) {
            OnClosed(locked, error);
          }
        });
    if (attached) {
      // 复用的同源连接是 HTTP/1.1：之前为 h2 建的占位条目永远不会被消费。
      AbandonH2Placeholder(context, /*disable_http2_for_waiting=*/true);
      StartHttp1(context);
      return;
    }
    context->client.reset();
    context->reused_connection = false;
  }

  TlsClientOptions options;
  options.host = context->url.host;
  options.port = EffectivePort(context->url);
  options.use_tls = https_target;
  if (context->proxy.enabled()) {
    options.connect_host = context->proxy.host;
    options.connect_port = context->proxy.port;
    if (context->proxy_tunnel) {
      options.proxy_mode = context->proxy.type == ProxyConfig::Type::kSocks5
                               ? TlsClientOptions::ProxyMode::kSocks5
                               : TlsClientOptions::ProxyMode::kHttpConnect;
      options.proxy_username = context->proxy.username;
      options.proxy_password = context->proxy.password;
    }
  }
  options.verify_peer = context->request.verify_ssl;
  options.ca_file = context->request.ca_file;
  options.ca_path = context->request.ca_path;
  options.enable_session_cache = context->request.enable_tls_session_cache;
  options.fingerprint = options.use_tls ? context->tls : nullptr;
  options.alps_settings =
      context->h2 != nullptr ? context->h2->SerializeSettingsPayload() : "";
  if (!context->request.enable_http2 || context->request.http_version == 1) {
    options.alpn_override = {"http/1.1"};
  }

  context->client = std::make_unique<TlsClient>(thread.loop());
  h1_created_count.fetch_add(1, std::memory_order_relaxed);
  std::weak_ptr<RequestContext> weak = context;
  const bool connecting = context->client->Connect(
      std::move(options),
      [this, weak](int status, const std::string& error) {
        if (auto context = weak.lock()) {
          OnConnected(context, status, error);
        }
      },
      [this, weak](const char* data, size_t size) {
        if (auto context = weak.lock()) {
          OnData(context, data, size);
        }
      },
      [this, weak](const std::string& error) {
        if (auto context = weak.lock()) {
          OnClosed(context, error);
        }
      });
  if (!connecting) {
    // Connect 失败会同步触发 close 回调，这里不再重复处理。
    return;
  }
}

void NetworkService::Impl::BuildHeaders(
    const std::shared_ptr<RequestContext>& context) {
  const HttpRequest& request = context->request;
  std::vector<std::pair<std::string, std::string>> headers;
  headers.reserve(request.ordered_headers.size() +
                  request.headers.All().size() + 16);

  for (const auto& header : request.ordered_headers) {
    if (!HasHeader(headers, header.first)) {
      headers.push_back(header);
    }
  }

  if (context->profile != nullptr && request.browser_headers) {
    BuildBrowserHeaders(*context->profile, context->url, &headers);
  }

  for (const auto& [name, value] : request.headers.All()) {
    if (!HasHeader(headers, name)) {
      headers.emplace_back(name, value);
    }
  }

  const bool has_custom_ua = HasHeader(request.ordered_headers, "user-agent") ||
                             request.headers.Has("user-agent");
  if (!has_custom_ua && !HasHeader(headers, "user-agent")) {
    if (context->profile != nullptr) {
      headers.emplace_back("user-agent", context->profile->user_agent);
    } else if (!request.user_agent.empty()) {
      headers.emplace_back("user-agent", request.user_agent);
    } else if (request.send_default_user_agent) {
      headers.emplace_back("user-agent", std::string(kDefaultUserAgent));
    }
  }
  if (request.decompress && !HasHeader(headers, "accept-encoding")) {
    headers.emplace_back("accept-encoding", "gzip, deflate, br, zstd");
  }

  // Chrome 的 HTTP/1.1 与 HTTP/2 都使用小写头名。
  if (context->profile != nullptr) {
    for (auto& [name, value] : headers) {
      LowerInPlace(&name);
    }
  }
  context->headers = std::move(headers);
}

// ---------------------------------------------------------------------------
// 连接建立
// ---------------------------------------------------------------------------
void NetworkService::Impl::OnConnected(
    const std::shared_ptr<RequestContext>& context,
    int /*status*/,
    const std::string& /*error*/) {
  if (context->finished) {
    return;
  }
  context->response.namelookup_time_ms = context->client->dns_time_ms();
  context->response.connect_time_ms = context->client->connect_time_ms();
  context->response.tls_time_ms = context->client->tls_time_ms();
  context->response.alpn = context->client->alpn();
  context->response.tls_ja3 = context->client->ja3();
  if (context->url.scheme == "https") {
    if (context->client->tls_session_reused()) {
      tls_resumed_count.fetch_add(1, std::memory_order_relaxed);
    } else {
      tls_handshake_count.fetch_add(1, std::memory_order_relaxed);
    }
  }
  context->phase = RequestContext::Phase::kActive;

  const bool use_http2 = context->request.enable_http2 &&
                         context->request.http_version != 1 &&
                         context->response.alpn == "h2";
  if (use_http2) {
    StartHttp2(context);
  } else {
    AbandonH2Placeholder(context, /*disable_http2_for_waiting=*/true);
    StartHttp1(context);
  }
}

void NetworkService::Impl::StartHttp1(
    const std::shared_ptr<RequestContext>& context) {
  const HttpRequest& request = context->request;
  const std::string method = MethodOf(request);
  const std::string target =
      context->proxy_absolute
          ? (context->url.scheme + "://" + HostHeader(context->url) +
             RequestTarget(context->url))
          : RequestTarget(context->url);

  // 直接序列化请求报文，避免为头部再复制一份 vector、也避免每个头名做一次
  // LowerAscii 小字符串分配（IEquals 内部按字符比较）。
  const std::string computed_host = HostHeader(context->url);
  std::string_view host_value{computed_host};
  bool has_content_length = false;
  bool has_proxy_connection = false;
  bool has_proxy_authorization = false;
  for (const auto& [name, value] : context->headers) {
    if (IEquals(name, "host")) {
      host_value = value;
    } else if (IEquals(name, "content-length")) {
      has_content_length = true;
    } else if (IEquals(name, "proxy-connection")) {
      has_proxy_connection = true;
    } else if (IEquals(name, "proxy-authorization")) {
      has_proxy_authorization = true;
    }
  }

  const bool body_method =
      method == "POST" || method == "PUT" || method == "PATCH";
  const bool needs_content_length =
      (body_method || !request.body.empty()) && !has_content_length;
  const bool needs_proxy_connection =
      context->proxy_absolute && !has_proxy_connection;
  const bool needs_proxy_authorization =
      context->proxy_absolute &&
      (!context->proxy.username.empty() || !context->proxy.password.empty()) &&
      !has_proxy_authorization;

  size_t estimated = method.size() + target.size() + host_value.size() +
                     request.body.size() + 64;
  for (const auto& [name, value] : context->headers) {
    estimated += name.size() + value.size() + 4;
  }
  if (needs_proxy_authorization) {
    estimated += 128;
  }
  std::string message;
  message.reserve(estimated + 32);
  const bool browser_headers = context->profile != nullptr;
  message.append(method).append(1, ' ').append(target).append(" HTTP/1.1\r\n");
  message.append(browser_headers ? "Host: " : "host: ")
      .append(host_value)
      .append("\r\n");
  if (browser_headers) {
    // Chrome 的 HTTP/1.1 请求带 Connection: keep-alive（h2 禁止该头）。
    message.append("Connection: keep-alive\r\n");
  }
  for (const auto& [name, value] : context->headers) {
    if (IEquals(name, "host") || IEquals(name, "priority")) {
      // host 已按连接池 URL 重写；Chrome 的 HTTP/1.1 不发 priority 头。
      continue;
    }
    if (browser_headers) {
      AppendHttp1HeaderName(&message, name);
    } else {
      message.append(name);
    }
    message.append(": ").append(value).append("\r\n");
  }
  if (needs_content_length) {
    char buffer[24];
    const auto result =
        std::to_chars(buffer, buffer + sizeof(buffer), request.body.size());
    message.append(browser_headers ? "Content-Length: " : "content-length: ")
        .append(buffer, result.ptr)
        .append("\r\n");
  }
  if (needs_proxy_connection) {
    message.append("proxy-connection: keep-alive\r\n");
  }
  if (needs_proxy_authorization) {
    message.append("proxy-authorization: ")
        .append(BasicProxyAuthorization(context->proxy.username,
                                        context->proxy.password))
        .append("\r\n");
  }
  message.append("\r\n").append(request.body);

  context->response.protocol = "http/1.1";
  context->http1 = AcquireParser(request.method == HttpMethod::kHead ||
                                 (!request.method_string.empty() &&
                                  IEquals(request.method_string, "head")));
  if (!context->client->WriteOwned(std::move(message))) {
    FinishError(context, "发送 HTTP/1.1 请求失败", false, false);
  }
}

std::unique_ptr<Http1Parser> NetworkService::Impl::AcquireParser(
    bool expect_no_body) {
  if (!parser_pool.empty()) {
    std::unique_ptr<Http1Parser> parser = std::move(parser_pool.back());
    parser_pool.pop_back();
    parser->Reset(expect_no_body);
    return parser;
  }
  return std::make_unique<Http1Parser>(expect_no_body);
}

void NetworkService::Impl::ReleaseParser(std::unique_ptr<Http1Parser> parser) {
  if (parser == nullptr) {
    return;
  }
  if (parser_pool.size() >= kMaxParserPool) {
    return;  // 超出上限直接析构，避免池无限增长
  }
  parser_pool.push_back(std::move(parser));
}

void NetworkService::Impl::StartQuic(
    const std::shared_ptr<RequestContext>& context) {
  context->response.protocol = "h3";
  context->response.alpn = "h3";
  context->http1 = AcquireParser(false);

  QuicClient::Options options;
  options.host = context->url.host;
  options.port = EffectivePort(context->url);
  options.method = MethodOf(context->request);
  options.path = RequestTarget(context->url);
  options.headers = context->headers;
  options.body = context->request.body;
  options.user_agent = context->request.user_agent;
  options.verify_peer = context->request.verify_ssl;
  options.ca_file = context->request.ca_file;
  options.ca_path = context->request.ca_path;
  options.fingerprint = context->tls;
  if (context->proxy.enabled()) {
    options.proxy_enabled = true;
    options.proxy_host = context->proxy.host;
    options.proxy_port = context->proxy.port;
    options.proxy_username = context->proxy.username;
    options.proxy_password = context->proxy.password;
  }
  options.enable_session_resume =
      context->request.enable_tls_session_cache &&
      !context->quic_resume_retried;
  options.migrate_after_handshake =
      context->request.enable_quic_migration && !context->proxy.enabled();

  const bool reuse = reuse_connections.load(std::memory_order_relaxed);
  std::weak_ptr<RequestContext> weak = context;
  auto make_data = [this, weak]() {
    return QuicClient::DataCallback([this, weak](const char* data,
                                                 size_t size) {
      std::string chunk(data, size);
      thread.PostTask([this, weak, chunk = std::move(chunk)]() {
        if (auto locked = weak.lock()) {
          OnData(locked, chunk.data(), chunk.size());
        }
      });
    });
  };
  auto make_done = [this, weak]() {
    return QuicClient::DoneCallback([this, weak](int error,
                                                 const std::string& message) {
      thread.PostTask([this, weak, error, message]() {
        if (auto locked = weak.lock()) {
          FinishQuic(locked, error, message);
        }
      });
    });
  };

  if (reuse) {
    auto it = quic_pool.find(context->quic_pool_key);
    if (it != quic_pool.end()) {
      const uint64_t request_id =
          it->second->StartRequest(options, make_data(), make_done());
      if (request_id != 0) {
        context->quic = it->second;
        context->quic_request = request_id;
        context->reused_connection = true;
        quic_reused_count.fetch_add(1, std::memory_order_relaxed);
        context->response.namelookup_time_ms = 0.0;
        context->response.connect_time_ms = 0.0;
        context->response.tls_time_ms = 0.0;
        context->phase = RequestContext::Phase::kActive;
        return;
      }
    }
  }

  auto client = std::make_shared<QuicClient>(thread.loop());
  const std::string key = context->quic_pool_key;
  const QuicClient* raw_client = client.get();
  const uint64_t request_id = client->Start(
      std::move(options), make_data(), make_done(),
      [this, key, raw_client]() {
        thread.PostTask([this, key, raw_client]() {
          auto it = quic_pool.find(key);
          if (it != quic_pool.end() && it->second.get() == raw_client) {
            quic_pool.erase(it);
          }
        });
      });
  if (request_id == 0) {
    FinishError(context, "启动 HTTP/3 连接失败", false, false);
    return;
  }
  if (reuse) {
    quic_pool[key] = client;
  }
  quic_created_count.fetch_add(1, std::memory_order_relaxed);
  context->quic = std::move(client);
  context->quic_request = request_id;
  context->phase = RequestContext::Phase::kActive;
}

void NetworkService::Impl::FinishQuic(
    const std::shared_ptr<RequestContext>& context,
    int error,
    const std::string& message) {
  if (context->finished) {
    return;
  }
  if (error != 0 && !context->quic_resume_retried &&
      message.find("会话恢复失败") != std::string::npos) {
    context->quic_resume_retried = true;
    context->quic.reset();
    context->quic_request = 0;
    context->http1 = AcquireParser(false);
    context->response = HttpResponse{};
    StartQuic(context);
    return;
  }
  if (error != 0) {
    FinishError(context,
                message.empty() ? "HTTP/3 请求失败" : message,
                /*aborted=*/false, /*timed_out=*/false);
    return;
  }
  if (context->http1 == nullptr) {
    FinishError(context, "HTTP/3 响应缺少解析器", false, false);
    return;
  }
  if (!context->http1->done() && !context->http1->Finish()) {
    FinishError(context, "HTTP/3 响应被截断", false, false);
    return;
  }
  if (context->http1->done()) {
    FinishSuccess(context);
  } else {
    FinishError(context, "HTTP/3 响应不完整", false, false);
  }
}

void NetworkService::Impl::StartHttp2(
    const std::shared_ptr<RequestContext>& context) {
  const std::string& key = context->h2_pool_key;
  std::shared_ptr<H2Entry> entry = context->h2_entry;
  if (entry == nullptr) {
    // 没有占位（例如 reuse 关闭时）：新建并登记。
    entry = std::make_shared<H2Entry>();
    entry->key = key;
    entry->waiting.push_back(context);
    h2_pool[key] = entry;
    context->h2_entry = entry;
  }
  entry->client = std::move(context->client);
  TlsClient* transport = entry->client.get();
  entry->connection = std::make_shared<H2Connection>(
      [transport](const void* data, size_t size) {
        return transport->Write(data, size);
      },
      *context->h2);
  entry->connecting = false;
  entry->last_used = Clock::now();
  h2_created_count.fetch_add(1, std::memory_order_relaxed);

  // transport 的读写/关闭都路由到共享连接（而不是单个请求）。
  std::weak_ptr<H2Entry> weak_entry = entry;
  const bool attached = entry->client->Attach(
      [this, weak_entry](const char* data, size_t size) {
        if (auto locked = weak_entry.lock()) {
          if (locked->connection != nullptr) {
            locked->connection->OnData(data, size);
          }
        }
      },
      [this, weak_entry](const std::string& error) {
        if (auto locked = weak_entry.lock()) {
          OnH2EntryClosed(locked, error);
        }
      });
  if (!attached) {
    FailH2Entry(entry, "HTTP/2 连接复用失败");
    return;
  }

  std::string error;
  if (!entry->connection->Start(&error)) {
    FailH2Entry(entry, error.empty() ? "HTTP/2 前言发送失败" : error);
    return;
  }
  DrainH2Waiting(entry);
}

void NetworkService::Impl::StartH2OnEntry(
    const std::shared_ptr<RequestContext>& context,
    const std::shared_ptr<H2Entry>& entry) {
  const HttpRequest& request = context->request;
  H2Request h2_request;
  h2_request.method = MethodOf(request);
  h2_request.scheme = context->url.scheme;
  h2_request.authority = HostHeader(context->url);
  h2_request.path = RequestTarget(context->url);
  h2_request.headers = std::move(context->headers);
  h2_request.body = request.body;

  std::weak_ptr<RequestContext> weak = context;
  H2Connection::StreamCallbacks callbacks;
  callbacks.on_headers = [this, weak](const ResponseStartInfo& info) {
    if (auto locked = weak.lock()) {
      OnResponseHead(locked, info);
    }
  };
  callbacks.on_data = [this, weak](const char* data, size_t size) {
    auto locked = weak.lock();
    if (!locked || locked->finished) {
      return;
    }
    std::string chunk(data, size);
    ProcessBody(locked, std::move(chunk));
  };
  callbacks.on_complete = [this, weak](int error, const std::string& message) {
    auto locked = weak.lock();
    if (!locked || locked->finished) {
      return;
    }
    if (locked->phase == RequestContext::Phase::kRedirect) {
      return;
    }
    if (error == 0) {
      FinishSuccess(locked);
    } else {
      FinishError(locked, message.empty() ? "HTTP/2 请求失败" : message, false,
                  false);
    }
  };

  std::string error;
  const uint32_t stream =
      entry->connection->SendRequest(h2_request, std::move(callbacks), &error);
  if (stream == 0) {
    FinishError(context, error.empty() ? "HTTP/2 请求失败" : error, false,
                false);
    return;
  }
  context->h2_entry = entry;
  context->h2_stream = stream;
  context->response.protocol = "h2";
  context->response.alpn = "h2";
  context->response.h2_fingerprint =
      entry->connection->fingerprint().ToAkamaiString();
  entry->last_used = Clock::now();
}

void NetworkService::Impl::DrainH2Waiting(
    const std::shared_ptr<H2Entry>& entry) {
  std::vector<std::shared_ptr<RequestContext>> waiting =
      std::move(entry->waiting);
  entry->waiting.clear();
  for (const auto& context : waiting) {
    if (context == nullptr || context->finished) {
      continue;
    }
    StartH2OnEntry(context, entry);
  }
}

void NetworkService::Impl::FailH2Entry(std::shared_ptr<H2Entry> entry,
                                       const std::string& reason) {
  if (entry == nullptr || entry->closing) {
    return;
  }
  entry->closing = true;
  if (entry->connection != nullptr) {
    entry->connection->Shutdown(reason);
  }
  RemoveH2Entry(entry);
  std::vector<std::shared_ptr<RequestContext>> waiting =
      std::move(entry->waiting);
  entry->waiting.clear();
  for (const auto& context : waiting) {
    if (context != nullptr && !context->finished) {
      FinishError(context, reason, false, false);
    }
  }
  if (entry->client != nullptr) {
    entry->client->Detach();
    entry->client->Close();
  }
  retired_h2_entries.push_back(entry);
}

// 连接最终没有走 h2（ALPN 协商为 http/1.1）或建立过程中被取消：此时
// StartHttp2() 永远不会消费这个 connecting 占位条目，必须把它从池里摘掉，
// 否则同源后续请求会一直排进 entry->waiting 等一个永远不会完成的“连接”。
// 已经排队的请求在这里重新发起（ALPN 已确认不是 h2 时直接回退 HTTP/1.1）。
void NetworkService::Impl::AbandonH2Placeholder(
    const std::shared_ptr<RequestContext>& context,
    bool disable_http2_for_waiting) {
  std::shared_ptr<H2Entry> entry = context->h2_entry;
  if (entry == nullptr || entry->connection != nullptr || !entry->connecting ||
      context->client == nullptr) {
    return;
  }

  entry->connecting = false;
  entry->closing = true;
  RemoveH2Entry(entry);
  context->h2_entry.reset();

  std::vector<std::shared_ptr<RequestContext>> waiting =
      std::move(entry->waiting);
  entry->waiting.clear();
  for (const auto& pending : waiting) {
    if (pending == nullptr || pending == context || pending->finished) {
      continue;
    }
    pending->h2_entry.reset();
    pending->client.reset();
    ReleaseParser(std::move(pending->http1));
    pending->http1.reset();
    pending->h2_stream = 0;
    pending->phase = RequestContext::Phase::kConnecting;
    pending->reused_connection = false;
    pending->transport_closed = false;
    if (disable_http2_for_waiting) {
      // 该来源的 ALPN 已确认不是 h2，排队请求直接回退 HTTP/1.1，避免再次占位。
      pending->request.enable_http2 = false;
    }
    thread.PostTask([this, pending]() {
      if (pending->finished) {
        return;
      }
      StartAttempt(pending);
    });
  }
}

std::shared_ptr<H2Entry> NetworkService::Impl::TakeH2Entry(
    const std::string& key) {
  auto it = h2_pool.find(key);
  if (it == h2_pool.end()) {
    return nullptr;
  }
  const std::shared_ptr<H2Entry>& entry = it->second;
  if (entry->connecting || entry->closing || entry->connection == nullptr ||
      !entry->connection->usable() || entry->client == nullptr ||
      !entry->client->connected()) {
    return nullptr;
  }
  return entry;
}

void NetworkService::Impl::OnH2EntryClosed(
    const std::shared_ptr<H2Entry>& entry,
    const std::string& error) {
  if (entry->closing) {
    return;
  }
  entry->closing = true;
  if (entry->connection != nullptr) {
    entry->connection->Shutdown(error.empty() ? "HTTP/2 连接已关闭" : error);
  }
  RemoveH2Entry(entry);
  retired_h2_entries.push_back(entry);
}

void NetworkService::Impl::RemoveH2Entry(
    const std::shared_ptr<H2Entry>& entry) {
  auto it = h2_pool.find(entry->key);
  if (it != h2_pool.end() && it->second == entry) {
    h2_pool.erase(it);
  }
}

void NetworkService::Impl::RetireH2Entry(
    const std::shared_ptr<H2Entry>& entry) {
  if (entry == nullptr || entry->closing) {
    return;
  }
  entry->closing = true;
  if (entry->connection != nullptr) {
    entry->connection->Shutdown("HTTP/2 连接已淘汰");
  }
  RemoveH2Entry(entry);
  if (entry->client != nullptr) {
    entry->client->Detach();
    entry->client->Close();
  }
  retired_h2_entries.push_back(entry);
}

void NetworkService::Impl::PurgeH2Entries() {
  const Clock::time_point now = Clock::now();
  std::vector<std::shared_ptr<H2Entry>> retiring;
  for (auto& [key, entry] : h2_pool) {
    if (entry->connecting) {
      // 连接建立超时（None 连接成功）：失败掉并让排队请求重试。
      if (now - entry->last_used > std::chrono::seconds(kIdleTimeoutSeconds)) {
        retiring.push_back(entry);
      }
      continue;
    }
    const bool dead = entry->closing || entry->connection == nullptr ||
                      !entry->connection->usable() ||
                      entry->client == nullptr || !entry->client->connected();
    const bool idle =
        entry->connection != nullptr &&
        entry->connection->active_streams() == 0 &&
        now - entry->last_used > std::chrono::seconds(kIdleTimeoutSeconds);
    if (dead || idle) {
      retiring.push_back(entry);
    }
  }
  for (const auto& entry : retiring) {
    RetireH2Entry(entry);
  }
  PurgeRetiredH2Entries();
}

void NetworkService::Impl::PurgeRetiredH2Entries() {
  for (auto it = retired_h2_entries.begin(); it != retired_h2_entries.end();) {
    if ((*it)->client == nullptr || (*it)->client->close_finished()) {
      it = retired_h2_entries.erase(it);
    } else {
      ++it;
    }
  }
}

// ---------------------------------------------------------------------------
// 数据
// ---------------------------------------------------------------------------
void NetworkService::Impl::OnData(
    const std::shared_ptr<RequestContext>& context,
    const char* data,
    size_t size) {
  if (context->finished) {
    return;
  }
  if (context->phase == RequestContext::Phase::kRedirect) {
    return;
  }
  if (context->http1 == nullptr) {
    return;
  }

  const bool decoding =
      context->decoder != nullptr && context->decoder->active();
  // discard_body：直接让 llhttp 丢掉 body，不写 response.body、也不经过 temp。
  const bool discard_body = context->request.discard_body;
  const bool direct =
      !discard_body && !context->request.onprogress && !decoding;
  std::string temp;
  std::string* target =
      discard_body ? nullptr : (direct ? &context->response.body : &temp);
  if (!context->http1->Feed(std::string_view(data, size), target)) {
    FinishError(context, "HTTP/1.1 响应解析失败: " + context->http1->error(),
                false, false);
    return;
  }
  const int head_status = context->http1->head().status_code;
  const bool interim =
      head_status >= 100 && head_status < 200 && head_status != 101;
  if (!context->headers_delivered && head_status != 0 && !interim) {
    ResponseStartInfo info;
    info.status_code = head_status;
    info.status_text = context->http1->head().status_text;
    info.url = context->url.full;
    info.headers = context->http1->head().headers;
    OnResponseHead(context, std::move(info));
    if (context->finished || context->redirect_pending) {
      return;
    }
    // Feed 里已经在头部之前写入 body 的原始字节：如果最终协商出压缩编码，
    // 需要把这部分补解压。
    if (direct && context->decoder != nullptr && context->decoder->active() &&
        !context->response.body.empty()) {
      std::string raw = std::move(context->response.body);
      context->response.body.clear();
      std::string decoded;
      std::string error;
      if (!context->decoder->Decode(raw.data(), raw.size(), &decoded, &error)) {
        FinishError(context, "响应解压失败: " + error, false, false);
        return;
      }
      context->response.body = std::move(decoded);
    }
  }
  if (!temp.empty()) {
    ProcessBody(context, std::move(temp));
    if (context->finished) {
      return;
    }
  }
  if (context->http1->done()) {
    FinishSuccess(context);
  }
}

void NetworkService::Impl::OnResponseHead(
    const std::shared_ptr<RequestContext>& context,
    ResponseStartInfo info) {
  if (context->finished || context->headers_delivered) {
    return;
  }
  // 1xx（100 Continue / 103 Early Hints）是临时响应，必须继续等最终响应；
  // 101 Switching Protocols 例外：升级成功，按最终响应返回。
  if (info.status_code >= 100 && info.status_code < 200 &&
      info.status_code != 101) {
    return;
  }
  context->response.status_code = info.status_code;
  context->response.status_text = info.status_text;

  std::string location;
  if (const std::string* value = FindHeader(info.headers, "location")) {
    location = *value;
  }
  // start_info 只在 onloadstart 回调期间有效；这里直接接管头部，回调后再把
  // 头部 move 给 response，避免"回调拷贝 + 响应再拷贝"两份开销。
  context->start_info = std::move(info);
  if (MaybeFollowRedirect(context, context->response.status_code, location)) {
    context->response.body.clear();
    return;
  }

  context->headers_delivered = true;
  const bool discard_only =
      context->request.discard_body && !context->request.onprogress;
  // 提前按 Content-Length 预留响应体，避免大响应反复扩容。
  if (context->http1 != nullptr && context->request.decompress &&
      !discard_only) {
    const uint64_t length = context->http1->head().ContentLength();
    if (length != std::numeric_limits<uint64_t>::max() &&
        length <= (64u << 20)) {
      context->response.body.reserve(static_cast<size_t>(length));
    }
  }
  if (context->request.decompress && !discard_only) {
    context->decoder = std::make_unique<ContentDecoder>();
    const std::string* encoding =
        FindHeader(context->start_info.headers, "content-encoding");
    std::string decode_error;
    if (encoding != nullptr &&
        !context->decoder->Init(*encoding, &decode_error)) {
      // 不支持的编码：保留原始字节（并记录在 error_message 之外）。
      context->decoder.reset();
    }
    if (context->decoder != nullptr && context->decoder->active()) {
      context->response.was_compressed = true;
    }
  }
  if (context->request.onloadstart) {
    context->request.onloadstart(context->start_info);
  }
  context->response.headers =
      HttpHeaders::FromVector(std::move(context->start_info.headers));
}

bool NetworkService::Impl::MaybeFollowRedirect(
    const std::shared_ptr<RequestContext>& context,
    int32_t status,
    const std::string& location) {
  const HttpRequest& request = context->request;
  if (!request.follow_redirects || status == 0 || location.empty() ||
      !IsRedirectStatus(status)) {
    return false;
  }
  if (context->redirect_count >= request.max_redirects) {
    return false;
  }

  context->redirect_count += 1;
  context->response.redirect_count = context->redirect_count;
  context->redirect_url = ResolveLocation(context->url, location);

  const std::string method = MethodOf(request);
  if (status == 303 || ((status == 301 || status == 302) && method == "POST")) {
    if (!request.method_string.empty()) {
      context->request.method_string = "GET";
    } else {
      context->request.method = HttpMethod::kGet;
    }
    context->request.body.clear();
  }

  context->redirect_pending = true;
  context->phase = RequestContext::Phase::kRedirect;
  if (context->h2_entry != nullptr) {
    // HTTP/2：取消当前流，连接留给其它请求继续复用。
    auto entry = context->h2_entry;
    if (context->h2_stream != 0 && entry->connection != nullptr) {
      entry->connection->CancelStream(context->h2_stream);
    }
    context->h2_entry.reset();
    context->h2_stream = 0;
    thread.PostTask([this, context]() { StartAttempt(context); });
    return true;
  }
  if (context->client == nullptr) {
    // 还没建立连接就收到跳转：直接发起下一次请求。
    context->request.url = context->redirect_url;
    context->redirect_pending = false;
    StartAttempt(context);
    return true;
  }
  CloseTransport(context, RequestContext::Phase::kRedirect);
  return true;
}

void NetworkService::Impl::ProcessBody(
    const std::shared_ptr<RequestContext>& context,
    std::string chunk) {
  if (context->request.discard_body && !context->request.onprogress) {
    return;  // 只需要状态码/头部：不缓冲、不解压、不复制
  }
  std::string decoded;
  if (context->decoder != nullptr && context->decoder->active()) {
    std::string error;
    if (!context->decoder->Decode(chunk.data(), chunk.size(), &decoded,
                                  &error)) {
      FinishError(context, "响应解压失败: " + error, false, false);
      return;
    }
  } else {
    decoded = std::move(chunk);
  }
  if (decoded.empty()) {
    return;
  }
  if (context->request.onprogress) {
    context->request.onprogress(decoded.data(), decoded.size());
  }
  if (context->request.discard_body) {
    return;  // 已流式回调，不落 response.body
  }
  if (context->response.body.empty()) {
    context->response.body = std::move(decoded);
  } else {
    context->response.body += decoded;
  }
}

// ---------------------------------------------------------------------------
// 结束
// ---------------------------------------------------------------------------
void NetworkService::Impl::FinishSuccess(
    const std::shared_ptr<RequestContext>& context) {
  if (context->finished) {
    return;
  }
  if (context->decoder != nullptr && context->decoder->active()) {
    std::string tail;
    std::string error;
    if (!context->decoder->Finish(&tail, &error)) {
      FinishError(context, "响应解压收尾失败: " + error, false, false);
      return;
    }
    if (!tail.empty()) {
      context->response.body += tail;
      if (context->request.onprogress) {
        context->request.onprogress(tail.data(), tail.size());
      }
    }
  }

  context->finished = true;
  context->response.success = true;
  context->response.error_message.clear();
  if (context->http1 != nullptr) {
    context->response.status_code = context->http1->head().status_code;
    if (context->response.status_text.empty()) {
      context->response.status_text = context->http1->head().status_text;
    }
  }
  context->response.total_time_ms = MsSince(context->started_at);
  if (context->response.alpn.empty()) {
    context->response.alpn =
        context->client != nullptr ? context->client->alpn() : std::string();
  }
  if (context->response.tls_ja3.empty() && context->client != nullptr) {
    context->response.tls_ja3 = context->client->ja3();
  }
  succeeded_count.fetch_add(1, std::memory_order_relaxed);
  requests.erase(context->id);
  closing[context->id] = context;

  if (context->request.onload_owned) {
    context->request.onload_owned(std::move(context->response));
  } else if (context->request.onload) {
    context->request.onload(context->response);
  }
  if (context->request.onloadend) {
    context->request.onloadend();
  }
  // HTTP/3：连接归 quic_pool（或其它并发请求）所有，这里只释放本请求。
  if (context->quic != nullptr) {
    context->quic_request = 0;
    context->quic.reset();
    RemoveContext(context);
    return;
  }
  // keep-alive：把还活着的 HTTP/1.1 连接放回池里，避免下次重新握手。
  const bool pooled = reuse_connections.load(std::memory_order_relaxed) &&
                      ReturnToPool(context);
  if (!pooled) {
    CloseTransport(context, RequestContext::Phase::kClosing);
  }
}

void NetworkService::Impl::FinishError(
    const std::shared_ptr<RequestContext>& context,
    std::string message,
    bool aborted,
    bool timed_out) {
  if (context->finished) {
    return;
  }
  context->finished = true;
  context->response.success = false;
  context->response.error_message = message;
  context->response.total_time_ms = MsSince(context->started_at);
  if (aborted) {
    aborted_count.fetch_add(1, std::memory_order_relaxed);
  } else if (timed_out) {
    timed_out_count.fetch_add(1, std::memory_order_relaxed);
  } else {
    failed_count.fetch_add(1, std::memory_order_relaxed);
  }
  requests.erase(context->id);
  closing[context->id] = context;

  if (aborted) {
    if (context->request.onabort) {
      context->request.onabort();
    }
  } else if (timed_out) {
    if (context->request.ontimeout) {
      context->request.ontimeout();
    }
  } else {
    if (context->request.onerror) {
      context->request.onerror(message);
    }
  }
  if (context->request.onloadend) {
    context->request.onloadend();
  }
  CloseTransport(context, RequestContext::Phase::kClosing);
}

void NetworkService::Impl::OnTimeout(
    const std::shared_ptr<RequestContext>& context) {
  if (context->finished) {
    return;
  }
  FinishError(context, "请求超时", false, true);
}

void NetworkService::Impl::ScheduleTimeout(
    const std::shared_ptr<RequestContext>& context) {
  if (context->request.timeout_ms <= 0 ||
      context->deadline != Clock::time_point{}) {
    return;
  }
  context->deadline =
      Clock::now() + std::chrono::milliseconds(
                         static_cast<int64_t>(context->request.timeout_ms));
  timeout_heap.emplace(context->deadline, context->id);
  if (!timeout_tick_armed) {
    timeout_tick_armed = true;
    thread.PostDelayedTask([this]() { OnTimeoutTick(); }, kTimeoutTickMs);
  }
}

void NetworkService::Impl::OnTimeoutTick() {
  timeout_tick_armed = false;
  const Clock::time_point now = Clock::now();
  while (!timeout_heap.empty() && timeout_heap.top().first <= now) {
    const std::pair<Clock::time_point, uint64_t> entry = timeout_heap.top();
    timeout_heap.pop();
    const auto it = requests.find(entry.second);
    if (it == requests.end()) {
      continue;
    }
    // 注意拷贝 shared_ptr：FinishError 会从 requests 里 erase，引用会悬空。
    const std::shared_ptr<RequestContext> context = it->second;
    if (context->finished || context->deadline != entry.first) {
      continue;
    }
    OnTimeout(context);
  }
  if (requests.empty()) {
    // 全部请求已结束：堆里剩下的都是迟到条目，直接丢弃。
    timeout_heap = decltype(timeout_heap){};
    return;
  }
  if (!timeout_heap.empty()) {
    timeout_tick_armed = true;
    thread.PostDelayedTask([this]() { OnTimeoutTick(); }, kTimeoutTickMs);
  }
}

// ---------------------------------------------------------------------------
// 连接关闭 / 跳转 / 清理
// ---------------------------------------------------------------------------
void NetworkService::Impl::OnClosed(
    const std::shared_ptr<RequestContext>& context,
    const std::string& error) {
  context->transport_closed = true;
  if (context->finished) {
    thread.PostTask([this, context]() { RemoveContext(context); });
    return;
  }

  if (context->phase == RequestContext::Phase::kRedirect) {
    context->redirect_pending = false;
    context->request.url = context->redirect_url;
    // 在下一个任务里销毁旧 transport 并重新发起，避免在回调栈上释放它。
    thread.PostTask([this, context]() {
      context->client.reset();
      context->h2_entry.reset();
      context->h2_stream = 0;
      ReleaseParser(std::move(context->http1));
      context->http1.reset();
      StartAttempt(context);
    });
    return;
  }

  // 正在为同源请求建立 HTTP/2 连接时失败：排队等待的请求一起失败。
  if (context->h2_entry != nullptr && context->h2_entry->connecting) {
    FailH2Entry(context->h2_entry,
                error.empty() ? "HTTP/2 连接建立失败" : error);
    return;
  }

  // 复用来的连接可能已被服务端关掉：换一条新连接重试一次。
  if (!context->headers_delivered && context->reused_connection &&
      !context->retried && !error.empty()) {
    context->retried = true;
    thread.PostTask([this, context]() {
      context->client.reset();
      context->h2_entry.reset();
      context->h2_stream = 0;
      ReleaseParser(std::move(context->http1));
      context->http1.reset();
      context->reused_connection = false;
      context->transport_closed = false;
      StartAttempt(context);
    });
    return;
  }

  if (context->http1 != nullptr) {
    if (!context->http1->done()) {
      const bool finished = context->http1->Finish();
      if (finished && context->http1->done()) {
        FinishSuccess(context);
        return;
      }
    } else {
      FinishSuccess(context);
      return;
    }
  }

  FinishError(context, error.empty() ? "连接已关闭" : error,
              /*aborted=*/false,
              /*timed_out=*/false);
}

void NetworkService::Impl::CancelQuicRequest(
    const std::shared_ptr<RequestContext>& context) {
  if (context->quic == nullptr) {
    context->quic_request = 0;
    return;
  }
  if (context->quic_request != 0) {
    context->quic->CancelRequest(context->quic_request);
    context->quic_request = 0;
  }
  context->quic.reset();
}

void NetworkService::Impl::CloseTransport(
    const std::shared_ptr<RequestContext>& context,
    RequestContext::Phase next_phase) {
  context->phase = next_phase;
  const bool already_closing = context->close_requested;
  context->close_requested = true;
  CancelQuicRequest(context);
  // 正在建立 h2 连接时被取消：清掉占位条目，让同源排队请求重新发起。
  AbandonH2Placeholder(context, /*disable_http2_for_waiting=*/false);
  if (context->h2_entry != nullptr) {
    auto& waiting = context->h2_entry->waiting;
    waiting.erase(std::remove(waiting.begin(), waiting.end(), context),
                  waiting.end());
    if (context->h2_stream != 0 && context->h2_entry->connection != nullptr) {
      context->h2_entry->connection->CancelStream(context->h2_stream);
    }
    // 还没交给连接池的 transport（连接建立中被取消）：关闭并等 uv 收尾。
    if (context->client != nullptr) {
      RetireIdleClient(std::move(context->client));
      context->transport_closed = true;
    }
    // h2 的 transport 已经交给连接池或已退役，同步移除是安全的。
    RemoveContext(context);
    return;
  }
  if (context->client == nullptr) {
    RemoveContext(context);
    return;
  }
  if (context->transport_closed) {
    thread.PostTask([this, context]() { RemoveContext(context); });
    return;
  }
  context->client->Close();
}

void NetworkService::Impl::RemoveContext(
    const std::shared_ptr<RequestContext>& context) {
  closing.erase(context->id);
  requests.erase(context->id);
  context->client.reset();
  CancelQuicRequest(context);
  context->h2_entry.reset();
  context->h2_stream = 0;
  ReleaseParser(std::move(context->http1));
  context->http1.reset();
}

// ===========================================================================
// NetworkService
// ===========================================================================
NetworkService::NetworkService() : impl_(std::make_unique<Impl>()) {}

NetworkService::~NetworkService() {
  impl_->Stop();
}

NetworkService& SharedNetworkService() {
  static NetworkService* service = [] {
    auto* instance = new NetworkService();
    instance->Start();
    return instance;
  }();
  return *service;
}

bool NetworkService::Start() {
  return impl_->Start();
}

void NetworkService::Stop() {
  impl_->Stop();
}

bool NetworkService::IsRunning() const {
  if (!impl_->thread.IsRunning()) {
    return false;
  }
  for (const auto& shard : impl_->shards) {
    if (!shard->IsRunning()) {
      return false;
    }
  }
  return true;
}

NetworkService::RequestId NetworkService::Send(HttpRequest request) {
  const size_t shard_count = impl_->shards.size();
  if (shard_count != 0) {
    const size_t index = OriginHash(request.url) % shard_count;
    const RequestId local = impl_->shards[index]->Send(std::move(request));
    if (local == 0) {
      return 0;
    }
    return (static_cast<RequestId>(index + 1) << 56) | (local & kShardIdMask);
  }
  return impl_->Send(std::move(request));
}

bool NetworkService::Cancel(RequestId id) {
  if (!impl_->shards.empty()) {
    const uint64_t tag = id >> 56;
    if (tag != 0 && tag <= impl_->shards.size()) {
      return impl_->shards[tag - 1]->Cancel(id & kShardIdMask);
    }
  }
  return impl_->Cancel(id);
}

void NetworkService::PostTask(Task task) {
  if (!impl_->shards.empty()) {
    impl_->shards.front()->PostTask(std::move(task));
    return;
  }
  impl_->thread.PostTask(std::move(task));
}

void NetworkService::SetReuseConnections(bool enabled) {
  impl_->reuse_connections.store(enabled, std::memory_order_relaxed);
  for (auto& shard : impl_->shards) {
    shard->SetReuseConnections(enabled);
  }
}

void NetworkService::SetNetworkThreads(int count) {
  if (count < 1) {
    count = 1;
  } else if (count > 16) {
    count = 16;
  }
  impl_->network_threads = count;
}

int NetworkService::network_threads() const {
  return impl_->network_threads;
}

bool NetworkService::RegisterBrowserProfile(
    std::string name,
    const TlsFingerprint& tls,
    const H2Fingerprint& h2,
    std::string user_agent,
    std::vector<std::pair<std::string, std::string>> headers) {
  bool ok = impl_->RegisterBrowserProfile(name, tls, h2, user_agent, headers);
  for (auto& shard : impl_->shards) {
    ok =
        shard->RegisterBrowserProfile(name, tls, h2, user_agent, headers) && ok;
  }
  // Start() 之后才创建分片时重放（分片已存在时 EnsureShards 不会再创建）。
  impl_->profile_registrations.push_back(
      [name, tls, h2, user_agent, headers](NetworkService& service) {
        service.RegisterBrowserProfile(name, tls, h2, user_agent, headers);
      });
  return ok;
}

bool NetworkService::IsOnServiceThread() const {
  if (impl_->thread.IsCurrentThread()) {
    return true;
  }
  for (const auto& shard : impl_->shards) {
    if (shard->IsOnServiceThread()) {
      return true;
    }
  }
  return false;
}

NetworkService::Stats NetworkService::GetStats() const {
  Stats stats;
  stats.started = impl_->started_count.load(std::memory_order_relaxed);
  stats.succeeded = impl_->succeeded_count.load(std::memory_order_relaxed);
  stats.failed = impl_->failed_count.load(std::memory_order_relaxed);
  stats.timed_out = impl_->timed_out_count.load(std::memory_order_relaxed);
  stats.aborted = impl_->aborted_count.load(std::memory_order_relaxed);
  stats.h2_connections_created =
      impl_->h2_created_count.load(std::memory_order_relaxed);
  stats.h2_connections_reused =
      impl_->h2_reused_count.load(std::memory_order_relaxed);
  stats.h1_connections_created =
      impl_->h1_created_count.load(std::memory_order_relaxed);
  stats.h1_connections_reused =
      impl_->h1_reused_count.load(std::memory_order_relaxed);
  stats.quic_connections_created =
      impl_->quic_created_count.load(std::memory_order_relaxed);
  stats.quic_connections_reused =
      impl_->quic_reused_count.load(std::memory_order_relaxed);
  stats.tls_handshakes =
      impl_->tls_handshake_count.load(std::memory_order_relaxed);
  stats.tls_resumed = impl_->tls_resumed_count.load(std::memory_order_relaxed);
  for (const auto& shard : impl_->shards) {
    const Stats child = shard->GetStats();
    stats.started += child.started;
    stats.succeeded += child.succeeded;
    stats.failed += child.failed;
    stats.timed_out += child.timed_out;
    stats.aborted += child.aborted;
    stats.h2_connections_created += child.h2_connections_created;
    stats.h2_connections_reused += child.h2_connections_reused;
    stats.h1_connections_created += child.h1_connections_created;
    stats.h1_connections_reused += child.h1_connections_reused;
    stats.quic_connections_created += child.quic_connections_created;
    stats.quic_connections_reused += child.quic_connections_reused;
    stats.tls_handshakes += child.tls_handshakes;
    stats.tls_resumed += child.tls_resumed;
  }
  return stats;
}

HttpResponse NetworkService::Execute(HttpRequest request) {
  struct State {
    std::atomic<uint32_t> done{0};
    HttpResponse response;
  };
  auto state = std::make_shared<State>();
  const int32_t timeout_ms = request.timeout_ms;

  auto finish = [state](HttpResponse response) {
    state->response = std::move(response);
    state->done.store(1, std::memory_order_release);
    WakeAtomicFlag(&state->done);
  };

  request.onload_owned = [finish](HttpResponse&& response) {
    finish(std::move(response));
  };
  request.onerror = [finish](const std::string& error) {
    HttpResponse response;
    response.success = false;
    response.error_message = error;
    finish(std::move(response));
  };
  request.ontimeout = [finish]() {
    HttpResponse response;
    response.success = false;
    response.error_message = "请求超时";
    finish(std::move(response));
  };
  request.onabort = [finish]() {
    HttpResponse response;
    response.success = false;
    response.error_message = "请求已取消";
    finish(std::move(response));
  };

  if (Send(std::move(request)) == 0) {
    HttpResponse response;
    response.success = false;
    response.error_message = "网络服务未启动";
    return response;
  }

  const int wait_ms = timeout_ms > 0 ? timeout_ms + 30000 : 60000;
  if (!WaitForAtomicFlag(&state->done, 0, wait_ms)) {
    HttpResponse response;
    response.success = false;
    response.error_message = "等待响应超时";
    return response;
  }
  return std::move(state->response);
}

}  // namespace net
