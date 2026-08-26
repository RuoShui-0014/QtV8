#include "network/http_client_async.h"

#include <uv.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <string>

#include "base/callback.h"
#include "base/hash_map.h"
#include "curl/curl.h"
#include "spdlog/spdlog.h"

namespace net {

// ===========================================================================
// CA 证书包路径
// ===========================================================================
static std::string g_ca_bundle_path;

// ===========================================================================
// 内部数据结构
// ===========================================================================
namespace {

// 每个请求的上下文 (前置声明供回调使用)
struct RequestContext {
  HttpRequest request;  // 含所有回调字段
  uint64_t id{0};
  bool loadstart_fired{false};  // onloadstart 只触发一次

  // 响应数据
  std::string response_body;
  HttpHeaders response_headers;
  HttpResponse response;

  CURL* easy{nullptr};
  curl_slist* curl_headers{nullptr};

  // TLS 回调状态
  base::Callback<int(void*, void*)> tls_callback;

  ~RequestContext() {
    if (curl_headers) {
      curl_slist_free_all(curl_headers);
    }
    if (easy) {
      curl_easy_cleanup(easy);
    }
  }
};

// Socket 上下文 - 关联 uv_poll_t 与 curl socket
struct SocketContext {
  uv_poll_t poll_handle{};
  curl_socket_t sockfd{0};
  AsyncHttpClient::Impl* client_impl{nullptr};

  SocketContext() { std::memset(&poll_handle, 0, sizeof(poll_handle)); }
};

// ===========================================================================
// libcurl 回调 (在 RequestContext 定义之后)
// ===========================================================================

// 写回调 — 支持流式: userp 指向 RequestContext
size_t AsyncWriteCallback(void* contents,
                          size_t size,
                          size_t nmemb,
                          void* userp) {
  size_t total = size * nmemb;
  auto* ctx = static_cast<RequestContext*>(userp);
  ctx->response_body.append(static_cast<char*>(contents), total);
  // onprogress 回调
  if (ctx->request.onprogress) {
    ctx->request.onprogress(static_cast<const char*>(contents), total);
  }
  return total;
}

int AsyncXferInfoCallback(void* userp,
                          curl_off_t dltotal,
                          curl_off_t dlnow,
                          curl_off_t ultotal,
                          curl_off_t ulnow) {
  auto* ctx = static_cast<RequestContext*>(userp);
  if (!ctx->loadstart_fired && (dlnow > 0 || dltotal > 0)) {
    ctx->loadstart_fired = true;
    if (ctx->request.onloadstart) {
      ctx->request.onloadstart();
    }
  }
  return 0;
}

// 头回调 (userdata 指向 RequestContext)
size_t AsyncHeaderCallback(char* buffer,
                           size_t size,
                           size_t nitems,
                           void* userdata) {
  size_t total = size * nitems;
  auto* ctx = static_cast<RequestContext*>(userdata);

  if (!ctx->loadstart_fired) {
    ctx->loadstart_fired = true;
    if (ctx->request.onloadstart) {
      ctx->request.onloadstart();
    }
  }

  auto& headers = ctx->response_headers;
  std::string_view header(buffer, total);
  auto colon_pos = header.find(':');
  if (colon_pos != std::string_view::npos) {
    std::string key(header.substr(0, colon_pos));
    std::string value(header.substr(colon_pos + 1));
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
    headers.Add(std::move(key), std::move(value));
  }
  return total;
}

}  // namespace

// ===========================================================================
// AsyncHttpClient 内部实现
// ===========================================================================
struct AsyncHttpClient::Impl {
  uv_loop_t* loop_{nullptr};
  CURLM* multi_{nullptr};
  std::atomic<uint64_t> next_id_{1};
  std::mutex mutex_;

  // 活跃的请求
  base::FlatHashMap<CURL*, std::unique_ptr<RequestContext>> requests_;

  // 活跃的 socket 轮询句柄
  base::FlatHashMap<curl_socket_t, SocketContext*> sockets_;

  // 定时器句柄 (用于 curl 超时)
  uv_timer_t timer_{};

  bool running_{true};

  explicit Impl(uv_loop_t* loop) : loop_(loop) {
    multi_ = curl_multi_init();
    if (!multi_) {
      SPDLOG_ERROR("Failed to create curl multi handle");
      return;
    }

    // 初始化定时器
    uv_timer_init(loop_, &timer_);
    timer_.data = this;

    // 设置 socket 回调
    curl_multi_setopt(multi_, CURLMOPT_SOCKETFUNCTION, &OnSocketCallback);
    curl_multi_setopt(multi_, CURLMOPT_SOCKETDATA, this);
    // 设置定时器回调
    curl_multi_setopt(multi_, CURLMOPT_TIMERFUNCTION, &OnTimerCallback);
    curl_multi_setopt(multi_, CURLMOPT_TIMERDATA, this);
    // 设置最大并发连接
    curl_multi_setopt(multi_, CURLMOPT_MAX_TOTAL_CONNECTIONS, 128L);
    curl_multi_setopt(multi_, CURLMOPT_MAX_HOST_CONNECTIONS, 32L);
    // 增大连接缓存 (libcurl 默认会保持连接复用)
    curl_multi_setopt(multi_, CURLMOPT_MAXCONNECTS, 256L);
    // 管线和多路复用
    curl_multi_setopt(multi_, CURLMOPT_PIPELINING, CURLPIPE_MULTIPLEX);

    SPDLOG_TRACE("AsyncHttpClient initialized with libuv loop");
  }

  ~Impl() {
    running_ = false;

    // 清理所有 socket
    for (auto& [fd, ctx] : sockets_) {
      uv_poll_stop(&ctx->poll_handle);
      delete ctx;
    }
    sockets_.clear();

    // 清理定时器
    uv_timer_stop(&timer_);

    // 清理所有请求
    requests_.clear();

    // 清理 multi handle
    if (multi_) {
      curl_multi_cleanup(multi_);
      multi_ = nullptr;
    }

    SPDLOG_TRACE("AsyncHttpClient destroyed");
  }

  // ===================================================================
  // 添加请求到 multi handle
  // ===================================================================
  RequestId AddRequest(HttpRequest req) {
    auto request_context{std::make_unique<RequestContext>()};
    request_context->id = next_id_++;

    CURL* easy{curl_easy_init()};
    if (!easy) {
      SPDLOG_ERROR("Failed to create easy handle");
      return 0;
    }
    request_context->easy = easy;

    // ---- 配置 easy handle ----
    curl_easy_setopt(easy, CURLOPT_URL, req.url.c_str());
    curl_easy_setopt(easy, CURLOPT_PRIVATE, request_context.get());

    // ---- 持久选项 (提升性能) ----
    // HTTP/2 优先
    if (req.http_version == 2) {
      curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_2TLS);
    } else if (req.http_version == 1) {
      curl_easy_setopt(easy, CURLOPT_HTTP_VERSION, CURL_HTTP_VERSION_1_1);
    }
    // TCP FastOpen
    if (req.tcp_fast_open) {
      curl_easy_setopt(easy, CURLOPT_TCP_FASTOPEN, 1L);
    }
    // Keep-Alive
    curl_easy_setopt(easy, CURLOPT_TCP_KEEPALIVE, 1L);
    curl_easy_setopt(easy, CURLOPT_TCP_KEEPIDLE, 30L);
    curl_easy_setopt(easy, CURLOPT_TCP_KEEPINTVL, 10L);
    // 自动处理压缩编码
    curl_easy_setopt(easy, CURLOPT_ACCEPT_ENCODING, "");
    // 允许连接复用 (multi 接口默认共享连接池)
    curl_easy_setopt(easy, CURLOPT_FRESH_CONNECT, 0L);
    curl_easy_setopt(easy, CURLOPT_FORBID_REUSE, 0L);

    // HTTP 方法
    switch (req.method) {
      case HttpMethod::kGet:
        break;
      case HttpMethod::kPost:
        curl_easy_setopt(easy, CURLOPT_POST, 1L);
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE,
                         static_cast<long>(req.body.size()));
        break;
      case HttpMethod::kPut:
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "PUT");
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE,
                         static_cast<long>(req.body.size()));
        break;
      case HttpMethod::kDelete:
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "DELETE");
        break;
      case HttpMethod::kHead:
        curl_easy_setopt(easy, CURLOPT_NOBODY, 1L);
        break;
      case HttpMethod::kPatch:
        curl_easy_setopt(easy, CURLOPT_CUSTOMREQUEST, "PATCH");
        curl_easy_setopt(easy, CURLOPT_POSTFIELDS, req.body.c_str());
        curl_easy_setopt(easy, CURLOPT_POSTFIELDSIZE,
                         static_cast<long>(req.body.size()));
        break;
      default:
        break;
    }

    // 请求头
    for (const auto& [key, value] : req.headers.All()) {
      std::string header_str = key + ": " + value;
      request_context->curl_headers =
          curl_slist_append(request_context->curl_headers, header_str.c_str());
    }
    if (request_context->curl_headers) {
      curl_easy_setopt(easy, CURLOPT_HTTPHEADER, request_context->curl_headers);
    }

    curl_easy_setopt(easy, CURLOPT_USERAGENT, req.user_agent.c_str());
    curl_easy_setopt(easy, CURLOPT_TIMEOUT_MS,
                     static_cast<long>(req.timeout_ms));
    curl_easy_setopt(easy, CURLOPT_CONNECTTIMEOUT_MS,
                     static_cast<long>(req.timeout_ms / 2));

    if (req.follow_redirects) {
      curl_easy_setopt(easy, CURLOPT_FOLLOWLOCATION, 1L);
      curl_easy_setopt(easy, CURLOPT_MAXREDIRS,
                       static_cast<long>(req.max_redirects));
    }

    if (req.verify_ssl) {
      curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 1L);
      curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 2L);
      if (!g_ca_bundle_path.empty()) {
        curl_easy_setopt(easy, CURLOPT_CAINFO, g_ca_bundle_path.c_str());
      }
    } else {
      curl_easy_setopt(easy, CURLOPT_SSL_VERIFYPEER, 0L);
      curl_easy_setopt(easy, CURLOPT_SSL_VERIFYHOST, 0L);
    }

    if (!req.proxy.empty()) {
      curl_easy_setopt(easy, CURLOPT_PROXY, req.proxy.c_str());
    }

    // TLS 指纹
    // if (req.tls_fingerprint_id > 0) {
    //   request_context->tls_callback =
    //       TlsFingerprintSimulator::GetCallback(req.tls_fingerprint_id);
    //   curl_easy_setopt(easy, CURLOPT_SSL_CTX_FUNCTION,
    //                    TlsFingerprintSimulator::OnSslCtxCallback);
    //   curl_easy_setopt(easy, CURLOPT_SSL_CTX_DATA,
    //                    &request_context->tls_callback);
    // }

    // 响应回调 — userdata 传 ctx 指针，支持流式回调
    curl_easy_setopt(easy, CURLOPT_WRITEFUNCTION, AsyncWriteCallback);
    curl_easy_setopt(easy, CURLOPT_WRITEDATA, request_context.get());

    curl_easy_setopt(easy, CURLOPT_HEADERFUNCTION, AsyncHeaderCallback);
    curl_easy_setopt(easy, CURLOPT_HEADERDATA, request_context.get());

    // 进度回调 (用于 onloadstart / onprogress 触发)
    curl_easy_setopt(easy, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(easy, CURLOPT_XFERINFOFUNCTION, AsyncXferInfoCallback);
    curl_easy_setopt(easy, CURLOPT_XFERINFODATA, request_context.get());

    int add_result = curl_multi_add_handle(multi_, easy);
    SPDLOG_DEBUG("Async request added: id={}, url={}, add_result={}",
                 request_context->id, req.url, add_result);

    // 所有 req 字段使用完后，最后再移入 ctx
    request_context->request = std::move(req);

    // 添加到 multi handle（此时 ctx 中已持有完整的 request）
    RequestId id = request_context->id;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      requests_[easy] = std::move(request_context);
    }

    return id;
  }

  // ===================================================================
  // 取消请求
  // ===================================================================
  bool CancelRequest(RequestId id) {
    std::unique_ptr<RequestContext> ctx;
    CURL* easy{nullptr};
    {
      std::lock_guard<std::mutex> lock(mutex_);
      for (auto it{requests_.begin()}; it != requests_.end(); ++it) {
        RequestContext* rctx = static_cast<RequestContext*>(it->second.get());
        if (rctx->id == id) {
          easy = it->first;
          curl_multi_remove_handle(multi_, easy);
          ctx = std::move(it->second);
          requests_.erase(it);
          SPDLOG_DEBUG("Request cancelled: id={}", id);
          break;
        }
      }
    }
    if (ctx) {
      if (ctx->request.onabort) {
        ctx->request.onabort();
      }
      if (ctx->request.onloadend) {
        ctx->request.onloadend();
      }
      return true;
    }
    return false;
  }

  // ===================================================================
  // 处理已完成的消息
  // ===================================================================
  void ProcessMessages() {
    int msgs_in_queue = 0;
    CURLMsg* msg = nullptr;

    while ((msg = curl_multi_info_read(multi_, &msgs_in_queue))) {
      if (msg->msg != CURLMSG_DONE) {
        continue;
      }

      CURL* easy = msg->easy_handle;
      CURLcode result = msg->data.result;

      std::unique_ptr<RequestContext> ctx;
      {
        std::lock_guard<std::mutex> lock(mutex_);
        auto it = requests_.find(easy);
        if (it == requests_.end()) {
          continue;
        }
        ctx = std::move(it->second);
        requests_.erase(it);
      }

      // 从 multi 中移除
      curl_multi_remove_handle(multi_, easy);

      // 填充响应
      FillResponse(ctx.get(), result);

      // ---- XHR 风格回调 (从 request 上读取) ----
      auto& req{ctx->request};

      if (result == CURLE_OK && ctx->response.Ok()) {
        if (req.onload) {
          req.onload(ctx->response);
        }
      } else if (result == CURLE_OPERATION_TIMEDOUT) {
        if (req.ontimeout) {
          req.ontimeout();
        }
        if (req.onerror) {
          req.onerror("Timeout");
        }
      } else if (result != CURLE_OK) {
        if (req.onerror) {
          req.onerror(ctx->response.error_message.empty()
                          ? curl_easy_strerror(result)
                          : ctx->response.error_message);
        }
      }

      if (req.onloadend) {
        req.onloadend();
      }

      ctx->request.onabort = nullptr;
      ctx->request.onerror = nullptr;
      ctx->request.onload = nullptr;
      ctx->request.onloadend = nullptr;
      ctx->request.onprogress = nullptr;
      ctx->request.ontimeout = nullptr;
    }
  }

  // ===================================================================
  // 填充响应数据
  // ===================================================================
  static void FillResponse(RequestContext* ctx, CURLcode result) {
    auto& resp = ctx->response;
    CURL* easy = ctx->easy;

    if (result == CURLE_OK) {
      resp.success = true;

      long status_code = 0;
      curl_easy_getinfo(easy, CURLINFO_RESPONSE_CODE, &status_code);
      resp.status_code = static_cast<int32_t>(status_code);

      double total_time = 0.0;
      curl_easy_getinfo(easy, CURLINFO_TOTAL_TIME, &total_time);
      resp.total_time_ms = total_time * 1000.0;

      double namelookup = 0.0;
      curl_easy_getinfo(easy, CURLINFO_NAMELOOKUP_TIME, &namelookup);
      resp.namelookup_time_ms = namelookup * 1000.0;

      double connect = 0.0;
      curl_easy_getinfo(easy, CURLINFO_CONNECT_TIME, &connect);
      resp.connect_time_ms = connect * 1000.0;

      double tls = 0.0;
      curl_easy_getinfo(easy, CURLINFO_APPCONNECT_TIME, &tls);
      resp.tls_time_ms = tls * 1000.0;

      char* eff_url = nullptr;
      curl_easy_getinfo(easy, CURLINFO_EFFECTIVE_URL, &eff_url);
      if (eff_url) {
        resp.effective_url = eff_url;
      }

      resp.body = std::move(ctx->response_body);
      resp.headers = std::move(ctx->response_headers);
    } else {
      resp.error_message = curl_easy_strerror(result);
      SPDLOG_ERROR("Async request failed: {} (code {})", resp.error_message,
                   static_cast<int>(result));
    }
  }

  // ===================================================================
  // Socket 回调 (CURLMOPT_SOCKETFUNCTION)
  // ===================================================================
  static int OnSocketCallback(CURL* /*easy*/,
                              curl_socket_t s,
                              int what,
                              void* userp,
                              void* /*socketp*/) {
    auto* impl{static_cast<Impl*>(userp)};

    switch (what) {
      case CURL_POLL_IN:
      case CURL_POLL_OUT:
      case CURL_POLL_INOUT:
        impl->RegisterSocket(s, what);
        break;
      case CURL_POLL_REMOVE:
        impl->UnregisterSocket(s);
        break;
      default:
        break;
    }

    return 0;
  }

  // ===================================================================
  // 注册 socket 到 libuv
  // ===================================================================
  void RegisterSocket(curl_socket_t s, int what) {
    SocketContext* sock_ctx = nullptr;

    auto it = sockets_.find(s);
    if (it != sockets_.end()) {
      sock_ctx = it->second;
      uv_poll_stop(&sock_ctx->poll_handle);
    } else {
      sock_ctx = new SocketContext();
      sock_ctx->sockfd = s;
      sock_ctx->client_impl = this;

      uv_poll_init_socket(loop_, &sock_ctx->poll_handle, (uv_os_sock_t)s);
      sock_ctx->poll_handle.data = sock_ctx;

      sockets_[s] = sock_ctx;
    }

    // 设置 poll 事件
    int events = 0;
    if (what == CURL_POLL_IN || what == CURL_POLL_INOUT) {
      events |= UV_READABLE;
    }
    if (what == CURL_POLL_OUT || what == CURL_POLL_INOUT) {
      events |= UV_WRITABLE;
    }

    uv_poll_start(&sock_ctx->poll_handle, events,
                  [](uv_poll_t* handle, int status, int events) {
                    auto* ctx = static_cast<SocketContext*>(handle->data);
                    if (!ctx || !ctx->client_impl) {
                      return;
                    }

                    int curl_evts = 0;
                    if (events & UV_READABLE) {
                      curl_evts |= CURL_CSELECT_IN;
                    }
                    if (events & UV_WRITABLE) {
                      curl_evts |= CURL_CSELECT_OUT;
                    }
                    if (status < 0) {
                      curl_evts |= CURL_CSELECT_ERR;
                    }

                    // 驱动 curl multi
                    int running_handles = 0;
                    curl_multi_socket_action(ctx->client_impl->multi_,
                                             ctx->sockfd, curl_evts,
                                             &running_handles);

                    // 处理完成的消息
                    ctx->client_impl->ProcessMessages();
                  });
  }

  // ===================================================================
  // 注销 socket
  // ===================================================================
  void UnregisterSocket(curl_socket_t s) {
    auto it = sockets_.find(s);
    if (it == sockets_.end()) {
      return;
    }

    uv_poll_stop(&it->second->poll_handle);
    uv_close(reinterpret_cast<uv_handle_t*>(&it->second->poll_handle),
             [](uv_handle_t* handle) {
               auto* ctx = static_cast<SocketContext*>(handle->data);
               delete ctx;
             });

    sockets_.erase(it);
  }

  // ===================================================================
  // 定时器回调 (CURLMOPT_TIMERFUNCTION)
  // ===================================================================
  static int OnTimerCallback(CURLM* /*multi*/, long timeout_ms, void* userp) {
    auto* impl = static_cast<Impl*>(userp);
    uv_timer_stop(&impl->timer_);

    if (timeout_ms < 0) {
      return 0;
    }

    // 启动定时器 - 统一通过 uv_timer 驱动
    uv_timer_start(
        &impl->timer_,
        [](uv_timer_t* handle) {
          auto* impl = static_cast<Impl*>(handle->data);
          if (!impl || !impl->running_) {
            return;
          }

          int running_handles = 0;
          curl_multi_socket_action(impl->multi_, CURL_SOCKET_TIMEOUT, 0,
                                   &running_handles);
          // 始终处理完成的消息，即使还有请求在运行
          impl->ProcessMessages();
        },
        timeout_ms > 0 ? timeout_ms : 1, 0);

    return 0;
  }
};

// ===========================================================================
// AsyncHttpClient 公开接口
// ===========================================================================

AsyncHttpClient::AsyncHttpClient(uv_loop_t* loop)
    : impl_(std::make_unique<Impl>(loop)) {}

AsyncHttpClient::~AsyncHttpClient() = default;

AsyncHttpClient::RequestId AsyncHttpClient::Send(HttpRequest request) {
  return impl_->AddRequest(std::move(request));
}

bool AsyncHttpClient::Cancel(RequestId id) {
  return impl_->CancelRequest(id);
}

void AsyncHttpClient::GlobalInit() {
  curl_global_init(CURL_GLOBAL_ALL);
}

void AsyncHttpClient::GlobalCleanup() {
  // libcurl 全局清理自动进行
}

void AsyncHttpClient::SetCaBundlePath(const std::string& path) {
  g_ca_bundle_path = path;
}

}  // namespace net
