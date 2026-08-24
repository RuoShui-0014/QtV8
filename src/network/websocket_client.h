#pragma once

#include <memory>
#include <string>
#include <string_view>

#include "base/config.h"
#include "network/websocket.h"

struct lws;

namespace net {

// ===========================================================================
// WebSocket 客户端 (基于 libwebsockets)
// ===========================================================================
class BASE_EXPORT WebSocketClient {
 public:
  WebSocketClient();
  ~WebSocketClient();

  WebSocketClient(const WebSocketClient&) = delete;
  WebSocketClient& operator=(const WebSocketClient&) = delete;

  // ===================================================================
  // 连接
  // ===================================================================
  void Connect(std::string_view url, uint32_t timeout_ms = 10000);
  void Close(uint16_t code = 1000, const std::string& reason = {});

  // ===================================================================
  // 发送
  // ===================================================================
  void Send(std::string_view text);
  void Send(const uint8_t* data, size_t length);

  // ===================================================================
  // 状态
  // ===================================================================
  [[nodiscard]] bool IsConnected() const;
  [[nodiscard]] bool IsConnecting() const;

  // ===================================================================
  // 事件循环驱动 (需要在 libuv 循环中周期性调用)
  // ===================================================================
  void Service();

  // ===================================================================
  // 回调
  // ===================================================================
  void SetOnOpen(WebSocketEventCallback callback);
  void SetOnMessage(WebSocketMessageCallback callback);
  void SetOnClose(WebSocketCloseCallback callback);
  void SetOnError(WebSocketErrorCallback callback);

  // Impl 公开以便 lws 回调访问
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
