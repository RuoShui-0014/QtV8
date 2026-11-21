#include "network/websocket_server.h"

#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <vector>

#include "base/hash_map.h"
#include "libwebsockets.h"
#include "spdlog/spdlog.h"
#include "uv.h"

namespace net {

// ===========================================================================
// 协议名称
// ===========================================================================
static constexpr const char* kWsProtocol = "dweb";

// ===========================================================================
// 会话数据
// ===========================================================================
struct PerSessionData {
  int client_id{0};
  bool initialized{false};

  // 出站背压：lws socket 饱和（写不完）时暂存的消息队列。
  struct PendingMessage {
    std::string data;
    lws_write_protocol wp{LWS_WRITE_TEXT};
  };
  std::deque<PendingMessage> pending;
  size_t pending_bytes{0};
};

// ===========================================================================
// 出站背压
//
// libwebsockets v4.5.2 的 lws_buflist_append_segment() 内置 sanity limit：
// 内部发送缓冲超过 1024 个 segment 就会报 "buflist reached sanity limit"
// 并直接杀掉连接。当生产者（如 console.log 通知）写入速率超过 socket
// 排空速率时，若持续调用 lws_write()，lws 会把写不完的数据累积进内部
// buflist，最终触发该 limit 导致调试会话断开。
//
// 这里维护用户态有界发送队列：
//  - 写入前/后都检查 lws_partial_buffered()，一旦 lws 内部仍有未排空数据
//    就停止调用 lws_write()，把剩余消息留在用户态队列，等
//    LWS_CALLBACK_SERVER_WRITEABLE 逐个排空；
//  - 队列超过上限时丢弃最旧消息（通常是 console 通知等高吞吐流量），
//    保证连接存活（DevTools 来不及展示的海量日志本来也会被丢弃）。
// ===========================================================================
static constexpr size_t kMaxPendingBytes = 4 * 1024 * 1024;  // 4MB
static constexpr size_t kMaxPendingMessages = 8192;

// 入队并丢弃最旧消息以维持积压上限。
static void AppendPending(PerSessionData* pss,
                          std::string message,
                          lws_write_protocol wp) {
  pss->pending_bytes += message.size();
  pss->pending.push_back({std::move(message), wp});
  while (pss->pending_bytes > kMaxPendingBytes ||
         pss->pending.size() > kMaxPendingMessages) {
    pss->pending_bytes -= pss->pending.front().data.size();
    pss->pending.pop_front();
  }
}

// 在 socket 可写时尽可能刷新待发队列。
// 返回 true 表示队列已清空；false 表示仍有积压，需要等待 WRITEABLE 继续。
static bool FlushPending(lws* wsi, PerSessionData* pss) {
  while (!pss->pending.empty()) {
    // lws 内部仍有未排空的发送缓冲（socket 饱和）时禁止继续 lws_write()，
    // 否则内部 buflist 会无限累积，触发 sanity limit。
    if (lws_partial_buffered(wsi)) {
      return false;
    }
    const PerSessionData::PendingMessage& msg = pss->pending.front();
    const size_t len = msg.data.size();
    std::vector<unsigned char> buf(LWS_PRE + len);
    std::memcpy(buf.data() + LWS_PRE, msg.data.data(), len);
    const int n =
        static_cast<int>(lws_write(wsi, buf.data() + LWS_PRE, len, msg.wp));
    pss->pending_bytes -= len;
    pss->pending.pop_front();
    if (n < 0) {
      // 写失败（连接已损坏），清空积压，交由 lws 关闭连接。
      pss->pending.clear();
      pss->pending_bytes = 0;
      return true;
    }
    if (lws_partial_buffered(wsi)) {
      return false;
    }
  }
  return true;
}

// ===========================================================================
// 服务端内部实现
// ===========================================================================
struct WebSocketServer::Impl {
  lws_context* context{nullptr};
  uv_loop_t* uv_loop{nullptr};
  uv_timer_t* lws_timer{nullptr};
  uint16_t port{0};
  bool running{false};

  int next_id{1};
  base::FlatHashMap<int, lws*> clients;
  std::mutex mutex;

  WsServerOpenCallback on_open;
  WsServerMessageCallback on_message;
  WsServerCloseCallback on_close;
  WsServerErrorCallback on_error;

  ~Impl() { Stop(); }

  void Stop() {
    running = false;
    if (lws_timer) {
      uv_timer_stop(lws_timer);
      uv_close(reinterpret_cast<uv_handle_t*>(lws_timer),
               [](uv_handle_t* h) { delete reinterpret_cast<uv_timer_t*>(h); });
      lws_timer = nullptr;
    }
    if (context) {
      lws_context_destroy(context);
      context = nullptr;
    }
    clients.clear();
  }

  int AddClient(lws* wsi) {
    std::lock_guard<std::mutex> lock(mutex);
    int id = next_id++;
    clients[id] = wsi;
    return id;
  }

  void RemoveClient(int id) {
    std::lock_guard<std::mutex> lock(mutex);
    clients.erase(id);
  }

  lws* FindWsi(int client_id) {
    std::lock_guard<std::mutex> lock(mutex);
    auto it = clients.find(client_id);
    return it != clients.end() ? it->second : nullptr;
  }

  // lws 事件循环泵 (由 libuv 定时器调用)
  static void LwsTimerCallback(uv_timer_t* timer) {
    auto* impl = static_cast<Impl*>(timer->data);
    if (impl && impl->context) {
      lws_service(impl->context, 0);
    }
  }
};

// ===========================================================================
// lws 协议回调
// ===========================================================================
static int LwsCallback(lws* wsi,
                       lws_callback_reasons reason,
                       void* user,
                       void* in,
                       size_t len) {
  auto* pss = static_cast<PerSessionData*>(user);
  auto* impl = static_cast<WebSocketServer::Impl*>(
      lws_context_user(lws_get_context(wsi)));

  if (!impl) {
    return -1;
  }

  switch (reason) {
    case LWS_CALLBACK_ESTABLISHED: {
      int id = impl->AddClient(wsi);
      pss->client_id = id;
      pss->initialized = true;
      SPDLOG_TRACE("[WS Server] Client {} connected", id);
      if (impl->on_open) {
        impl->on_open(id);
      }
      break;
    }

    case LWS_CALLBACK_RECEIVE: {
      if (!pss->initialized) {
        break;
      }

      bool is_final = lws_is_final_fragment(wsi);
      WebSocketMessage msg;
      msg.fin = is_final;

      if (lws_frame_is_binary(wsi)) {
        msg.opcode = WebSocketOpCode::kBinary;
      } else {
        msg.opcode = WebSocketOpCode::kText;
      }

      auto* data = static_cast<const uint8_t*>(in);
      msg.payload.assign(data, data + len);

      if (impl->on_message) {
        impl->on_message(pss->client_id, msg);
      }
      break;
    }

    case LWS_CALLBACK_CLOSED:
    case LWS_CALLBACK_CLOSED_HTTP: {
      if (pss->initialized) {
        int id = pss->client_id;
        if (impl->on_close) {
          impl->on_close(id, static_cast<uint16_t>(WebSocketCloseCode::kNormal),
                         "client closed");
        }
        impl->RemoveClient(id);
        SPDLOG_TRACE("[WS Server] Client {} disconnected", id);
      }
      break;
    }

    case LWS_CALLBACK_SERVER_WRITEABLE: {
      // socket 可写：排空用户态发送队列。仍有积压则继续等下一次可写，
      // 避免在 lws 内部 buflist 里无限累积触发 sanity limit。
      if (!pss->initialized) {
        break;
      }
      if (!FlushPending(wsi, pss)) {
        lws_callback_on_writable(wsi);
      }
      break;
    }

    default:
      break;
  }

  return 0;
}

// ===========================================================================
// 协议定义
// ===========================================================================
static const lws_protocols g_protocols[] = {
    {kWsProtocol, LwsCallback, sizeof(PerSessionData), 0},
    {nullptr, nullptr, 0, 0}};

// ===========================================================================
// 构造 / 析构
// ===========================================================================
WebSocketServer::WebSocketServer() : impl_(std::make_unique<Impl>()) {}

WebSocketServer::~WebSocketServer() = default;

// ===========================================================================
// 监听
// ===========================================================================
bool WebSocketServer::Listen(uv_loop_t* loop,
                             uint16_t port,
                             const std::string& host) {
  if (impl_->running) {
    return false;
  }

  // libwebsockets 默认把启动日志（"LWS: ..." / "Using foreign event loop"）
  // 直接写到 stderr；dweb 的 FTXUI 全屏界面会被这些行破坏。只保留错误和警告。
  static std::once_flag lws_log_once;
  std::call_once(lws_log_once,
                 [] { lws_set_log_level(LLL_ERR | LLL_WARN, nullptr); });

  lws_context_creation_info info{};
  info.port = port;
  info.options = LWS_SERVER_OPTION_LIBUV;
  info.count_threads = 1;
  void* uv_loop_array[]{loop};
  info.foreign_loops = uv_loop_array;
  info.iface = host.empty() ? nullptr : host.c_str();
  info.protocols = g_protocols;
  info.user = impl_.get();
  info.gid = -1;
  info.uid = -1;

  impl_->context = lws_create_context(&info);
  if (!impl_->context) {
    SPDLOG_ERROR("[WS Server] Failed to create lws context on port {}", port);
    return false;
  }

  impl_->uv_loop = loop;
  impl_->port = port;
  impl_->running = true;
  SPDLOG_TRACE("[WS Server] Listening on {}:{} (libwebsockets)", host, port);
  return true;
}

void WebSocketServer::Stop() {
  impl_->Stop();
}

void WebSocketServer::CloseAll() {
  std::vector<int> ids;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (const auto& [id, _] : impl_->clients) {
      ids.push_back(id);
    }
  }
  for (int id : ids) {
    CloseClient(id);
  }
}

// ===========================================================================
// 发送
//
// 所有发送都先入队再刷新：socket 空闲时立即写出（保持低延迟）；socket
// 饱和时消息留在用户态队列，由 LWS_CALLBACK_SERVER_WRITEABLE 排空，从而
// 避免 lws 内部 buflist 无限累积触发 sanity limit（见上面的背压说明）。
// ===========================================================================
void WebSocketServer::Send(int client_id, std::string_view text) {
  auto* wsi = impl_->FindWsi(client_id);
  if (!wsi) {
    return;
  }
  auto* pss = static_cast<PerSessionData*>(lws_wsi_user(wsi));
  if (!pss || !pss->initialized) {
    return;
  }
  AppendPending(pss, std::string(text), LWS_WRITE_TEXT);
  if (!FlushPending(wsi, pss)) {
    lws_callback_on_writable(wsi);
  }
}

void WebSocketServer::Send(int client_id, const uint8_t* data, size_t length) {
  auto* wsi = impl_->FindWsi(client_id);
  if (!wsi) {
    return;
  }
  auto* pss = static_cast<PerSessionData*>(lws_wsi_user(wsi));
  if (!pss || !pss->initialized) {
    return;
  }
  AppendPending(pss, std::string(reinterpret_cast<const char*>(data), length),
                LWS_WRITE_BINARY);
  if (!FlushPending(wsi, pss)) {
    lws_callback_on_writable(wsi);
  }
}

void WebSocketServer::Broadcast(std::string_view text) {
  std::vector<int> ids;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (const auto& [id, _] : impl_->clients) {
      ids.push_back(id);
    }
  }
  for (int id : ids) {
    Send(id, text);
  }
}

void WebSocketServer::Broadcast(const uint8_t* data, size_t length) {
  std::vector<int> ids;
  {
    std::lock_guard<std::mutex> lock(impl_->mutex);
    for (const auto& [id, _] : impl_->clients) {
      ids.push_back(id);
    }
  }
  for (int id : ids) {
    Send(id, data, length);
  }
}

void WebSocketServer::CloseClient(int client_id) {
  auto* wsi = impl_->FindWsi(client_id);
  if (!wsi) {
    return;
  }

  lws_close_reason(wsi, LWS_CLOSE_STATUS_NORMAL, (unsigned char*)"", 0U);
  lws_callback_on_writable(wsi);
}

// ===========================================================================
// 状态
// ===========================================================================
bool WebSocketServer::IsListening() const {
  return impl_->running;
}
uint16_t WebSocketServer::GetPort() const {
  return impl_->port;
}
int WebSocketServer::GetClientCount() const {
  std::lock_guard<std::mutex> lock(impl_->mutex);
  return static_cast<int>(impl_->clients.size());
}

// ===========================================================================
// 回调
// ===========================================================================
void WebSocketServer::SetOnOpen(WsServerOpenCallback callback) {
  impl_->on_open = std::move(callback);
}
void WebSocketServer::SetOnMessage(WsServerMessageCallback callback) {
  impl_->on_message = std::move(callback);
}
void WebSocketServer::SetOnClose(WsServerCloseCallback callback) {
  impl_->on_close = std::move(callback);
}
void WebSocketServer::SetOnError(WsServerErrorCallback callback) {
  impl_->on_error = std::move(callback);
}

}  // namespace net
