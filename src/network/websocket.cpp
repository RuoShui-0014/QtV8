#include "network/websocket.h"

namespace net {

// ===========================================================================
// WebSocket 工具函数
// ===========================================================================
// 本文件仅包含与 libwebsockets 配合使用的辅助工具。
// WebSocket 帧的编解码由 libwebsockets 内部处理。
//
// 主要功能实现在:
//   - websocket_server.cpp — 基于 libwebsockets 的 WebSocket 服务端
//   - websocket_client.cpp — 基于 libwebsockets 的 WebSocket 客户端
// ===========================================================================

// 目前 websocket.h 中的类型定义已足够，
// 无需额外的 .cpp 实现。此文件保留以供将来扩展。

}  // namespace net
