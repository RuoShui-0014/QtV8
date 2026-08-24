#include "network/websocket_client.h"

#include <atomic>
#include <cstring>
#include <string>
#include <vector>

#include "libwebsockets.h"
#include "spdlog/spdlog.h"

namespace net {

// ===========================================================================
// 会话数据
// ===========================================================================
struct PerSessionData {
  bool connected{false};
};

// ===========================================================================
// 客户端内部实现
// ===========================================================================
struct WebSocketClient::Impl {
  lws_context* context{nullptr};
  lws* wsi{nullptr};
  std::atomic<bool> connected{false};
  std::atomic<bool> connecting{false};

  WebSocketEventCallback on_open;
  WebSocketMessageCallback on_message;
  WebSocketCloseCallback on_close;
  WebSocketErrorCallback on_error;

  std::vector<std::string> send_queue;

  ~Impl() { Disconnect(); }

  void Disconnect() {
    connected = false;
    connecting = false;
    if (context) {
      lws_context_destroy(context);
      context = nullptr;
    }
    wsi = nullptr;
  }
};

// ===========================================================================
// lws 回调
// ===========================================================================
static int LwsCallback(lws* wsi,
                       lws_callback_reasons reason,
                       void* user,
                       void* in,
                       size_t len) {
  auto* pss = static_cast<PerSessionData*>(user);
  auto* impl = static_cast<WebSocketClient::Impl*>(
      lws_context_user(lws_get_context(wsi)));

  if (!impl) {
    return -1;
  }

  switch (reason) {
    case LWS_CALLBACK_CLIENT_ESTABLISHED: {
      pss->connected = true;
      impl->connected = true;
      impl->connecting = false;
      impl->wsi = wsi;
      SPDLOG_DEBUG("[WS Client] Connected");
      if (impl->on_open) {
        impl->on_open();
      }
      break;
    }

    case LWS_CALLBACK_CLIENT_RECEIVE: {
      if (!pss->connected) {
        break;
      }

      WebSocketMessage msg;
      msg.fin = lws_is_final_fragment(wsi);

      if (lws_frame_is_binary(wsi)) {
        msg.opcode = WebSocketOpCode::kBinary;
      } else {
        msg.opcode = WebSocketOpCode::kText;
      }

      auto* data = static_cast<const uint8_t*>(in);
      msg.payload.assign(data, data + len);

      if (impl->on_message) {
        impl->on_message(msg);
      }
      break;
    }

    case LWS_CALLBACK_CLIENT_CLOSED: {
      pss->connected = false;
      impl->connected = false;
      impl->connecting = false;
      SPDLOG_DEBUG("[WS Client] Disconnected");
      if (impl->on_close) {
        impl->on_close(static_cast<uint16_t>(WebSocketCloseCode::kNormal),
                       "connection closed");
      }
      break;
    }

    case LWS_CALLBACK_CLIENT_CONNECTION_ERROR: {
      impl->connecting = false;
      impl->connected = false;
      std::string err = in ? std::string(static_cast<const char*>(in), len)
                           : "connection error";
      SPDLOG_DEBUG("[WS Client] Connection error: {}", err);
      if (impl->on_error) {
        impl->on_error(err);
      }
      if (impl->on_close) {
        impl->on_close(static_cast<uint16_t>(WebSocketCloseCode::kAbnormal),
                       err);
      }
      break;
    }

    case LWS_CALLBACK_CLIENT_WRITEABLE: {
      if (!impl->send_queue.empty()) {
        auto& msg = impl->send_queue.front();
        unsigned char* buf = (unsigned char*)malloc(LWS_PRE + msg.size());
        std::memcpy(buf + LWS_PRE, msg.data(), msg.size());
        lws_write(wsi, buf + LWS_PRE, msg.size(), LWS_WRITE_TEXT);
        free(buf);
        impl->send_queue.erase(impl->send_queue.begin());
        if (!impl->send_queue.empty()) {
          lws_callback_on_writable(wsi);
        }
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
static const lws_protocols g_client_protocols[] = {
    {"dweb-client", LwsCallback, sizeof(PerSessionData), 0},
    {nullptr, nullptr, 0, 0}};

// ===========================================================================
// 构造 / 析构
// ===========================================================================
WebSocketClient::WebSocketClient() : impl_(std::make_unique<Impl>()) {}

WebSocketClient::~WebSocketClient() = default;

// ===========================================================================
// 连接
// ===========================================================================
void WebSocketClient::Connect(std::string_view url, uint32_t timeout_ms) {
  if (impl_->connecting || impl_->connected) {
    return;
  }

  impl_->connecting = true;

  // 创建 lws 上下文 (无 libuv 集成，通过 Service() 驱动)
  lws_context_creation_info info;
  std::memset(&info, 0, sizeof(info));

  info.port = CONTEXT_PORT_NO_LISTEN;
  info.protocols = g_client_protocols;
  info.user = impl_.get();
  info.options = LWS_SERVER_OPTION_DO_SSL_GLOBAL_INIT;
  info.gid = -1;
  info.uid = -1;
  info.timeout_secs = 10;

  impl_->context = lws_create_context(&info);
  if (!impl_->context) {
    impl_->connecting = false;
    if (impl_->on_error) {
      impl_->on_error("Failed to create lws context");
    }
    return;
  }

  // 解析 URL
  std::string url_str(url);
  std::string host, path;
  int port = 80;
  bool use_ssl = false;

  if (url_str.size() > 2 && url_str[0] == 'w' && url_str[1] == 's') {
    use_ssl = (url_str.size() > 2 && url_str[2] == 's');
    auto colon_slash = url_str.find("://");
    if (colon_slash == std::string::npos) {
      impl_->connecting = false;
      if (impl_->on_error) {
        impl_->on_error("Invalid URL: " + url_str);
      }
      return;
    }
    auto after_scheme = url_str.substr(colon_slash + 3);
    auto path_start = after_scheme.find('/');
    auto host_part = after_scheme.substr(0, path_start);

    auto host_colon = host_part.rfind(':');
    if (host_colon != std::string::npos) {
      host = host_part.substr(0, host_colon);
      port = std::stoi(std::string(host_part.substr(host_colon + 1)));
    } else {
      host = host_part;
      port = use_ssl ? 443 : 80;
    }
    path = (path_start != std::string::npos) ? after_scheme.substr(path_start)
                                             : "/";
  } else {
    impl_->connecting = false;
    if (impl_->on_error) {
      impl_->on_error("Invalid URL scheme: " + url_str);
    }
    return;
  }

  SPDLOG_DEBUG("[WS Client] Connecting to {}:{} ...", host, port);

  lws_client_connect_info connect_info;
  std::memset(&connect_info, 0, sizeof(connect_info));

  connect_info.context = impl_->context;
  connect_info.address = host.c_str();
  connect_info.port = port;
  connect_info.path = path.c_str();
  connect_info.host = host.c_str();
  connect_info.origin = host.c_str();
  connect_info.protocol = g_client_protocols[0].name;
  connect_info.pwsi = &impl_->wsi;

  if (use_ssl) {
    connect_info.ssl_connection = LCCSCF_USE_SSL;
  }

  lws_client_connect_via_info(&connect_info);

  // 执行初始事件循环让连接建立
  Service();
}

void WebSocketClient::Close(uint16_t code, const std::string& reason) {
  if (impl_->wsi) {
    lws_close_reason(impl_->wsi, (enum lws_close_status)code,
                     (unsigned char*)reason.c_str(),
                     (unsigned int)reason.size());
  }
  impl_->Disconnect();
}

// ===========================================================================
// 发送
// ===========================================================================
void WebSocketClient::Send(std::string_view text) {
  impl_->send_queue.push_back(std::string(text));
  if (impl_->wsi) {
    lws_callback_on_writable(impl_->wsi);
  }
  Service();
}

void WebSocketClient::Send(const uint8_t* data, size_t length) {
  impl_->send_queue.push_back(
      std::string(reinterpret_cast<const char*>(data), length));
  if (impl_->wsi) {
    lws_callback_on_writable(impl_->wsi);
  }
  Service();
}

// ===========================================================================
// 状态
// ===========================================================================
bool WebSocketClient::IsConnected() const {
  return impl_->connected;
}
bool WebSocketClient::IsConnecting() const {
  return impl_->connecting;
}

// ===========================================================================
// 事件循环驱动
// ===========================================================================
void WebSocketClient::Service() {
  if (impl_->context) {
    lws_service(impl_->context, 0);
    lws_service(impl_->context, 0);
  }
}

// ===========================================================================
// 回调
// ===========================================================================
void WebSocketClient::SetOnOpen(WebSocketEventCallback callback) {
  impl_->on_open = std::move(callback);
}
void WebSocketClient::SetOnMessage(WebSocketMessageCallback callback) {
  impl_->on_message = std::move(callback);
}
void WebSocketClient::SetOnClose(WebSocketCloseCallback callback) {
  impl_->on_close = std::move(callback);
}
void WebSocketClient::SetOnError(WebSocketErrorCallback callback) {
  impl_->on_error = std::move(callback);
}

}  // namespace net
