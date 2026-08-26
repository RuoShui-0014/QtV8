#pragma once

#include <memory>
#include <string>

#include "base/config.h"
#include "network/http.h"

namespace net {

// ===========================================================================
// 同步 HTTP 客户端
// ===========================================================================
//
// 基于 libcurl easy 接口的同步 HTTP/HTTPS 客户端。
// 每个请求都是阻塞的，适用于简单的一次性调用场景。
//
// 使用示例:
//   net::SyncHttpClient client;
//   auto resp = client.Get("https://httpbin.org/get");
//   auto resp2 = client.Post("https://httpbin.org/post", "{\"key\":\"value\"}",
//                            "application/json");
//
// ===========================================================================
class BASE_EXPORT SyncHttpClient {
 public:
  SyncHttpClient();
  ~SyncHttpClient();

  // 禁止拷贝
  SyncHttpClient(const SyncHttpClient&) = delete;
  SyncHttpClient& operator=(const SyncHttpClient&) = delete;

  // 允许移动
  SyncHttpClient(SyncHttpClient&&) = default;
  SyncHttpClient& operator=(SyncHttpClient&&) = default;

  // ===================================================================
  // 便捷方法
  // ===================================================================
  HttpResponse Get(std::string_view url, const HttpHeaders& headers = {});
  HttpResponse Post(std::string_view url,
                    std::string_view body,
                    std::string_view content_type = "application/json",
                    const HttpHeaders& headers = {});
  HttpResponse Put(std::string_view url,
                   std::string_view body,
                   std::string_view content_type = "application/json",
                   const HttpHeaders& headers = {});
  HttpResponse Delete(std::string_view url, const HttpHeaders& headers = {});
  HttpResponse Head(std::string_view url, const HttpHeaders& headers = {});

  // ===================================================================
  // 通用请求方法
  // ===================================================================
  HttpResponse Send(const HttpRequest& request);

  // ===================================================================
  // 全局初始化/清理 (引用计数)
  // ===================================================================
  static void GlobalInit();
  static void GlobalCleanup();

  // 设置 CA 证书包路径 (启用 SSL 验证时使用)
  static void SetCaBundlePath(const std::string& path);

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
