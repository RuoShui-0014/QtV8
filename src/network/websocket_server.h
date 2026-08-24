#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "base/config.h"
#include "network/websocket.h"

struct lws;
struct lws_context;
struct lws_vhost;
struct uv_loop_s;
typedef struct uv_loop_s uv_loop_t;

namespace net {

// ===========================================================================
// WebSocket 服务端 (基于 libwebsockets + libuv)
// ===========================================================================
class BASE_EXPORT WebSocketServer {
 public:
  WebSocketServer();
  ~WebSocketServer();

  WebSocketServer(const WebSocketServer&) = delete;
  WebSocketServer& operator=(const WebSocketServer&) = delete;

  // ===================================================================
  bool Listen(uv_loop_t* loop,
              uint16_t port,
              const std::string& host = "0.0.0.0");
  void Stop();
  void CloseAll();

  void Send(int client_id, std::string_view text);
  void Send(int client_id, const uint8_t* data, size_t length);
  void Broadcast(std::string_view text);
  void Broadcast(const uint8_t* data, size_t length);
  void CloseClient(int client_id);

  [[nodiscard]] bool IsListening() const;
  [[nodiscard]] uint16_t GetPort() const;
  [[nodiscard]] int GetClientCount() const;

  void SetOnOpen(WsServerOpenCallback callback);
  void SetOnMessage(WsServerMessageCallback callback);
  void SetOnClose(WsServerCloseCallback callback);
  void SetOnError(WsServerErrorCallback callback);

  // Impl 公开以便 lws 回调访问
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
