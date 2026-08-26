#include "network/http_client_sync.h"

#include <cstring>
#include <string>

#include "curl/curl.h"
#include "spdlog/spdlog.h"

namespace net {

// ===========================================================================
// libcurl 写回调
// ===========================================================================
namespace {

size_t WriteCallback(void* contents, size_t size, size_t nmemb, void* userp) {
  size_t total = size * nmemb;
  auto* body = static_cast<std::string*>(userp);
  body->append(static_cast<char*>(contents), total);
  return total;
}

struct CurlHandlePool {
  // 预创建一批 CURL 句柄并复用，避免反复创建/销毁的开销
  // 同时也让 libcurl 的连接缓存得以跨请求复用
  CURL* Get() {
    CURL* handle = nullptr;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (!pool_.empty()) {
        handle = pool_.back();
        pool_.pop_back();
      }
    }
    if (!handle) {
      handle = curl_easy_init();
    } else {
      curl_easy_reset(handle);
    }
    return handle;
  }

  void Put(CURL* handle) {
    if (!handle) {
      return;
    }
    std::lock_guard<std::mutex> lock(mutex_);
    // 限制池大小避免无限增长
    if (pool_.size() < kMaxPoolSize) {
      pool_.push_back(handle);
    } else {
      curl_easy_cleanup(handle);
    }
  }

  ~CurlHandlePool() {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto* h : pool_) {
      curl_easy_cleanup(h);
    }
    pool_.clear();
  }

  static constexpr size_t kMaxPoolSize = 16;
  std::mutex mutex_;
  std::vector<CURL*> pool_;
};

static CurlHandlePool g_handle_pool;

size_t HeaderCallback(char* buffer,
                      size_t size,
                      size_t nitems,
                      void* userdata) {
  size_t total = size * nitems;
  auto* headers = static_cast<HttpHeaders*>(userdata);

  std::string_view header(buffer, total);
  // 跳过状态行 (HTTP/1.1 200 OK) 和空行
  auto colon_pos = header.find(':');
  if (colon_pos != std::string_view::npos) {
    std::string key(header.substr(0, colon_pos));
    std::string value(header.substr(colon_pos + 1));

    // 去除首尾空白
    while (!key.empty() &&
           (key.back() == ' ' || key.back() == '\r' || key.back() == '\n')) {
      key.pop_back();
    }
    while (!value.empty() && (value.front() == ' ' || value.front() == '\r' ||
                              value.front() == '\n')) {
      value.erase(value.begin());
    }
    while (!value.empty() && (value.back() == ' ' || value.back() == '\r' ||
                              value.back() == '\n')) {
      value.pop_back();
    }

    headers->Add(std::move(key), std::move(value));
  }

  return total;
}

}  // namespace

// ===========================================================================
// CA 证书包路径
// ===========================================================================
static std::string g_ca_bundle_path;

// ===========================================================================
// 内部实现
// ===========================================================================
struct SyncHttpClient::Impl {
  Impl() { GlobalInit(); }
  ~Impl() { GlobalCleanup(); }

  // 持久选项 (只需设置一次的跨请求选项)
  void ApplyPersistentOptions(CURL* curl) {
    // HTTP/2 优先
    curl_easy_setopt(curl, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
    // TCP FastOpen
    curl_easy_setopt(curl, CURLOPT_TCP_FASTOPEN, 1L);
    // 启用 Keep-Alive
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPIDLE, 30L);
    curl_easy_setopt(curl, CURLOPT_TCP_KEEPINTVL, 10L);
    // 自动处理编码
    curl_easy_setopt(curl, CURLOPT_ACCEPT_ENCODING, "");
    // 允许连接复用
    curl_easy_setopt(curl, CURLOPT_FRESH_CONNECT, 0L);
    curl_easy_setopt(curl, CURLOPT_FORBID_REUSE, 0L);
  }

  // 将 HttpRequest 转换为 libcurl 请求
  HttpResponse DoSend(const HttpRequest& req) {
    HttpResponse resp;

    CURL* curl = g_handle_pool.Get();
    if (!curl) {
      resp.error_message = "Failed to initialize curl handle";
      return resp;
    }

    // 应用持久选项 (每次 reset 后需要重新设置)
    ApplyPersistentOptions(curl);

    // ---- 设置 URL ----
    curl_easy_setopt(curl, CURLOPT_URL, req.url.c_str());

    // ---- 设置 HTTP 方法 ----
    switch (req.method) {
      case HttpMethod::kGet:
        break;  // 默认就是 GET
      case HttpMethod::kPost:
        curl_easy_setopt(curl, CURLOPT_POST, 1L);
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)req.body.size());
        break;
      case HttpMethod::kPut:
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PUT");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)req.body.size());
        break;
      case HttpMethod::kDelete:
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "DELETE");
        break;
      case HttpMethod::kHead:
        curl_easy_setopt(curl, CURLOPT_NOBODY, 1L);
        break;
      case HttpMethod::kPatch:
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "PATCH");
        curl_easy_setopt(curl, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(curl, CURLOPT_POSTFIELDSIZE, (long)req.body.size());
        break;
      case HttpMethod::kOptions:
        curl_easy_setopt(curl, CURLOPT_CUSTOMREQUEST, "OPTIONS");
        break;
      default:
        break;
    }

    // ---- 设置请求头 ----
    curl_slist* headers = nullptr;
    for (const auto& [key, value] : req.headers.All()) {
      std::string header_str = key + ": " + value;
      headers = curl_slist_append(headers, header_str.c_str());
    }
    // 设置默认 Content-Type（POST/PUT 且未指定时）
    if ((req.method == HttpMethod::kPost || req.method == HttpMethod::kPut ||
         req.method == HttpMethod::kPatch) &&
        req.body.find("Content-Type") == std::string::npos &&
        !req.headers.Has("content-type") && !req.headers.Has("Content-Type")) {
      // 不显式设置，由调用者决定
    }
    if (headers) {
      curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    }

    // ---- User-Agent ----
    curl_easy_setopt(curl, CURLOPT_USERAGENT, req.user_agent.c_str());

    // ---- 超时 ----
    curl_easy_setopt(curl, CURLOPT_TIMEOUT_MS, (long)req.timeout_ms);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT_MS,
                     (long)(req.timeout_ms / 2));

    // ---- 重定向 ----
    if (req.follow_redirects) {
      curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
      curl_easy_setopt(curl, CURLOPT_MAXREDIRS, (long)req.max_redirects);
    } else {
      curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 0L);
    }

    // ---- SSL 验证 ----
    if (req.verify_ssl) {
      curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 1L);
      curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 2L);
      if (!g_ca_bundle_path.empty()) {
        curl_easy_setopt(curl, CURLOPT_CAINFO, g_ca_bundle_path.c_str());
      }
    } else {
      curl_easy_setopt(curl, CURLOPT_SSL_VERIFYPEER, 0L);
      curl_easy_setopt(curl, CURLOPT_SSL_VERIFYHOST, 0L);
    }

    // ---- 代理 ----
    if (!req.proxy.empty()) {
      curl_easy_setopt(curl, CURLOPT_PROXY, req.proxy.c_str());
    }

    // ---- TLS 指纹模拟 ----
    // base::Callback<int(void*, void*)> tls_callback;
    // if (req.tls_fingerprint_id > 0) {
    //   tls_callback =
    //       TlsFingerprintSimulator::GetCallback(req.tls_fingerprint_id);
    //   curl_easy_setopt(curl, CURLOPT_SSL_CTX_FUNCTION,
    //                    TlsFingerprintSimulator::OnSslCtxCallback);
    //   curl_easy_setopt(curl, CURLOPT_SSL_CTX_DATA, &tls_callback);
    // }

    // ---- 响应回调 ----
    std::string response_body;
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, WriteCallback);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response_body);

    HttpHeaders response_headers;
    curl_easy_setopt(curl, CURLOPT_HEADERFUNCTION, HeaderCallback);
    curl_easy_setopt(curl, CURLOPT_HEADERDATA, &response_headers);

    // ---- 执行请求 ----
    CURLcode res = curl_easy_perform(curl);

    // ---- 解析响应 ----
    if (res == CURLE_OK) {
      resp.success = true;

      long status_code = 0;
      curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status_code);
      resp.status_code = static_cast<int32_t>(status_code);

      double total_time = 0.0;
      curl_easy_getinfo(curl, CURLINFO_TOTAL_TIME, &total_time);
      resp.total_time_ms = total_time * 1000.0;

      double namelookup = 0.0;
      curl_easy_getinfo(curl, CURLINFO_NAMELOOKUP_TIME, &namelookup);
      resp.namelookup_time_ms = namelookup * 1000.0;

      double connect = 0.0;
      curl_easy_getinfo(curl, CURLINFO_CONNECT_TIME, &connect);
      resp.connect_time_ms = connect * 1000.0;

      double tls = 0.0;
      curl_easy_getinfo(curl, CURLINFO_APPCONNECT_TIME, &tls);
      resp.tls_time_ms = tls * 1000.0;

      char* eff_url = nullptr;
      curl_easy_getinfo(curl, CURLINFO_EFFECTIVE_URL, &eff_url);
      if (eff_url) {
        resp.effective_url = eff_url;
      }

      resp.body = std::move(response_body);
      resp.headers = std::move(response_headers);
    } else {
      resp.error_message = curl_easy_strerror(res);
      SPDLOG_ERROR("SyncHttpClient request failed: {} (code {})",
                   resp.error_message, static_cast<int>(res));
    }

    // ---- 清理 ----
    if (headers) {
      curl_slist_free_all(headers);
    }
    g_handle_pool.Put(curl);

    return resp;
  }
};

// ===========================================================================
// 公开接口
// ===========================================================================

SyncHttpClient::SyncHttpClient() : impl_(std::make_unique<Impl>()) {}
SyncHttpClient::~SyncHttpClient() = default;

HttpResponse SyncHttpClient::Get(std::string_view url,
                                 const HttpHeaders& headers) {
  HttpRequest req;
  req.method = HttpMethod::kGet;
  req.url = url;
  req.headers = headers;
  return impl_->DoSend(req);
}

HttpResponse SyncHttpClient::Post(std::string_view url,
                                  std::string_view body,
                                  std::string_view content_type,
                                  const HttpHeaders& headers) {
  HttpRequest req;
  req.method = HttpMethod::kPost;
  req.url = url;
  req.body = body;
  req.headers = headers;

  // 自动添加 Content-Type (如果没有显式设置)
  if (!content_type.empty()) {
    req.headers.Set("Content-Type", std::string(content_type));
  }
  return impl_->DoSend(req);
}

HttpResponse SyncHttpClient::Put(std::string_view url,
                                 std::string_view body,
                                 std::string_view content_type,
                                 const HttpHeaders& headers) {
  HttpRequest req;
  req.method = HttpMethod::kPut;
  req.url = url;
  req.body = body;
  req.headers = headers;
  if (!content_type.empty()) {
    req.headers.Set("Content-Type", std::string(content_type));
  }
  return impl_->DoSend(req);
}

HttpResponse SyncHttpClient::Delete(std::string_view url,
                                    const HttpHeaders& headers) {
  HttpRequest req;
  req.method = HttpMethod::kDelete;
  req.url = url;
  req.headers = headers;
  return impl_->DoSend(req);
}

HttpResponse SyncHttpClient::Head(std::string_view url,
                                  const HttpHeaders& headers) {
  HttpRequest req;
  req.method = HttpMethod::kHead;
  req.url = url;
  req.headers = headers;
  return impl_->DoSend(req);
}

HttpResponse SyncHttpClient::Send(const HttpRequest& request) {
  return impl_->DoSend(request);
}

void SyncHttpClient::GlobalInit() {
  static bool initialized = false;
  if (!initialized) {
    curl_global_init(CURL_GLOBAL_ALL);
    initialized = true;
  }
}

void SyncHttpClient::GlobalCleanup() {
  // libcurl 全局清理在进程退出时自动进行
  // 手动调用可能导致问题，因此只做引用计数
}

void SyncHttpClient::SetCaBundlePath(const std::string& path) {
  g_ca_bundle_path = path;
}

}  // namespace net
