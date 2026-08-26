#pragma once

#include <memory>
#include <string>

#include "base/config.h"
#include "network/http.h"

// 前置声明
struct uv_loop_s;
typedef struct uv_loop_s uv_loop_t;

namespace net {

// ===========================================================================
// 异步 HTTP 客户端
// ===========================================================================
//
// 所有回调直接在 net::HttpRequest 上设置，例如:
//
//   net::HttpRequest req;
//   req.url = "https://example.com";
//   req.onload = [](const HttpResponse& r) { ... };
//   req.onprogress = [](const char* d, size_t s) { ... };
//   client.Send(req);
//
// ===========================================================================
class BASE_EXPORT AsyncHttpClient {
 public:
  explicit AsyncHttpClient(uv_loop_t* loop);
  ~AsyncHttpClient();

  AsyncHttpClient(const AsyncHttpClient&) = delete;
  AsyncHttpClient& operator=(const AsyncHttpClient&) = delete;
  AsyncHttpClient(AsyncHttpClient&&) = delete;
  AsyncHttpClient& operator=(AsyncHttpClient&&) = delete;

  // ===================================================================
  // 通用请求方法 — 回调直接在 request 上设置
  // ===================================================================
  struct RequestHandle;
  using RequestId = uint64_t;

  RequestId Send(HttpRequest request);

  // 取消请求
  bool Cancel(RequestId id);

  // 全局初始化/清理
  static void GlobalInit();
  static void GlobalCleanup();

  // 设置 CA 证书包路径 (启用 SSL 验证时使用)
  static void SetCaBundlePath(const std::string& path);

  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
