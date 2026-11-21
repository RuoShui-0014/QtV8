#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "base/callback.h"
#include "base/config.h"
#include "network/h2_fingerprint.h"
#include "network/http.h"

namespace net {

// ===========================================================================
// 一个 HTTP/2 请求
// ===========================================================================
struct H2Request {
  std::string method{"GET"};
  std::string scheme{"https"};
  std::string authority;
  std::string path{"/"};
  // 有序的常规请求头（不含伪头）。
  std::vector<std::pair<std::string, std::string>> headers;
  std::string body;
};

// ===========================================================================
// H2Connection —— 基于 nghttp2 的多路复用 HTTP/2 连接
// ===========================================================================
//
// 帧编解码、HPACK、流量控制、多路复用全部交给 nghttp2（xmake 包），本类只做：
//   * 连接前言：按 H2Fingerprint 的顺序/值提交 SETTINGS、连接级 WINDOW_UPDATE
//   * 请求：伪头顺序 + 常规头顺序，交给 nghttp2 编码
//   * 响应：把 nghttp2 的 header/data/stream-close 回调转成 StreamCallbacks
//
// 与 RFC 7540 优先级相关的差异：nghttp2 1.70 已把 PRIORITY 帧视为废弃（提交
// 优先级是 noop），所以 H2Fingerprint::priorities 不再单独发送；Chrome 本身
// 也不发独立 PRIORITY 帧（Akamai 指纹第三段是 0），对齐不受影响。
//
// 所有方法都必须在 transport 所属的 loop 线程调用。
// ===========================================================================
class BASE_EXPORT H2Connection {
 public:
  struct StreamCallbacks {
    base::Callback<void(const ResponseStartInfo&)> on_headers;
    base::Callback<void(const char* data, size_t size)> on_data;
    // error==0 表示正常结束。
    base::Callback<void(int error, const std::string& message)> on_complete;
  };

  // 写出 HTTP/2 字节（一般是 TLS transport 的 Write）。
  using WriteCallback = base::Callback<bool(const void* data, size_t size)>;

  H2Connection(WriteCallback write, const H2Fingerprint& fingerprint);
  ~H2Connection();

  H2Connection(const H2Connection&) = delete;
  H2Connection& operator=(const H2Connection&) = delete;

  // 发送连接前言（只能成功调用一次）。
  bool Start(std::string* error);

  // 发起一个请求，返回 stream id；0 表示失败。
  uint32_t SendRequest(const H2Request& request,
                       StreamCallbacks callbacks,
                       std::string* error);

  // 取消某个流（发送 RST_STREAM(CANCEL)）。
  void CancelStream(uint32_t stream_id);

  // 连接级失败：终止所有在途流。之后 usable() 为 false。
  void Shutdown(const std::string& reason);

  // 喂入 transport 收到的字节。
  void OnData(const char* data, size_t size);

  [[nodiscard]] bool started() const;
  [[nodiscard]] bool usable() const;
  [[nodiscard]] size_t active_streams() const;
  [[nodiscard]] const H2Fingerprint& fingerprint() const;
  [[nodiscard]] const std::string& error() const;

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
