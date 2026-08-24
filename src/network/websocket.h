#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback.h"
#include "base/config.h"

struct lws;

namespace net {

// ===========================================================================
// WebSocket 操作码 (RFC 6455 §11.8)
// ===========================================================================
enum class WebSocketOpCode : uint8_t {
  kContinuation = 0x0,
  kText = 0x1,
  kBinary = 0x2,
  kClose = 0x8,
  kPing = 0x9,
  kPong = 0xA,
};

// ===========================================================================
// WebSocket 关闭码 (RFC 6455 §7.4)
// ===========================================================================
enum class WebSocketCloseCode : uint16_t {
  kNormal = 1000,
  kGoingAway = 1001,
  kProtocolError = 1002,
  kUnsupportedData = 1003,
  kNoStatus = 1005,
  kAbnormal = 1006,
  kInvalidPayload = 1007,
  kPolicyViolation = 1008,
  kMessageTooBig = 1009,
  kMandatoryExtension = 1010,
  kInternalError = 1011,
  kServiceRestart = 1012,
  kTryAgainLater = 1013,
  kBadGateway = 1014,
  kTlsHandshake = 1015,
};

// ===========================================================================
// WebSocket 消息 (libwebsockets 解码后的数据)
// ===========================================================================
struct WebSocketMessage {
  WebSocketOpCode opcode{WebSocketOpCode::kText};
  std::vector<uint8_t> payload;
  bool fin{true};

  [[nodiscard]] std::string AsString() const {
    return {reinterpret_cast<const char*>(payload.data()), payload.size()};
  }
};

// ===========================================================================
// WebSocket 事件回调
// ===========================================================================
using WebSocketMessageCallback =
    base::Callback<void(const WebSocketMessage& msg)>;
using WebSocketEventCallback = base::Callback<void()>;
using WebSocketErrorCallback = base::Callback<void(const std::string& error)>;
using WebSocketCloseCallback =
    base::Callback<void(uint16_t code, const std::string& reason)>;

// ===========================================================================
// WebSocket 服务端回调 (按客户端)
// ===========================================================================
using WsServerOpenCallback = base::Callback<void(int client_id)>;
using WsServerMessageCallback =
    base::Callback<void(int client_id, const WebSocketMessage& msg)>;
using WsServerCloseCallback = base::Callback<
    void(int client_id, uint16_t code, const std::string& reason)>;
using WsServerErrorCallback =
    base::Callback<void(int client_id, const std::string& error)>;

}  // namespace net
