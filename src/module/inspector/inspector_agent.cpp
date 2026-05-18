#include "src/module/inspector/inspector_agent.h"

#include "src/base/logger.h"
#include "src/gui/v8_runner.h"
#include "src/module/context_handle.h"
#include "src/module/isolate_handle.h"

#ifdef DEBUG
#include <iostream>
#endif

namespace qtv8 {

InspectorAgent::InspectorAgent(V8Runner* v8_runner, const int port)
    : isolate_{v8_runner->GetHandle()->GetIsolate()},
      v8_runner_{v8_runner},
      port_{port} {
  LOG_INFO("Inspector agent create.");
  CreateServer();
}

InspectorAgent::~InspectorAgent() {
  Dispose();
  LOG_INFO("Inspector agent delete.");
}

void InspectorAgent::OnFrontendConnected() {
  DCODE({ std::cout << "V8Runner::OnFrontendConnected" << std::endl; });
  // 新客户端连接
  web_socket_client_ = web_socket_server_->nextPendingConnection();
  connect(web_socket_client_, &QWebSocket::textMessageReceived, this,
          &InspectorAgent::OnTextMessageReceived);
  connect(web_socket_client_, &QWebSocket::disconnected, this,
          &InspectorAgent::OnFrontendDisconnected);
  connect(web_socket_client_, &QWebSocket::errorOccurred, this,
          &InspectorAgent::OnErrorOccurred);
  // 创建新调试会话
  v8_session_ = inspector_->connect(
      1, this, v8_inspector::StringView{},
      v8_inspector::V8Inspector::ClientTrustLevel::kFullyTrusted,
      v8_inspector::V8Inspector::SessionPauseState::kWaitingForDebugger);
  const ContextHandle* context_handle{
      v8_runner_->GetHandle()->GetContextHandle()};
  AddContext(context_handle->GetContext(), "default");

  connected_ = true;
}

void InspectorAgent::OnFrontendDisconnected() {
  DCODE({ std::cout << "V8Runner::OnFrontendDisconnected" << std::endl; });
  const auto web_socket_client = qobject_cast<QWebSocket*>(sender());
  if (!web_socket_client) {
    return;
  }

  connected_ = false;
  if (running_nested_loop_ == true && v8_debug_runner_) {
    v8_debug_runner_->quit();
  }
  if (v8_session_) {
    v8_session_->stop();
  }
}

void InspectorAgent::OnTextMessageReceived(const QString& message) {
  class Task {
    InspectorAgent* agent_;
    const QString message_;

   public:
    Task(InspectorAgent* agent, const QString& message)
        : agent_{agent}, message_{message} {}
    ~Task() = default;

    void Run() const {
      // 将 QString 转换为 UTF-8 编码的字节数组
      const QByteArray utf8_message{message_.toUtf8()};
      // 创建 StringView，传递数据指针和长度
      const auto string_view{v8_inspector::StringView(
          reinterpret_cast<const uint8_t*>(utf8_message.constData()),
          utf8_message.size())};
      agent_->v8_session_->dispatchProtocolMessage(string_view);
    }
  };

  auto web_socket_client = qobject_cast<QWebSocket*>(sender());
  if (!web_socket_client || !v8_session_) {
    return;
  }

  if (running_nested_loop_ && waiting_debug_) {
    auto* task{new Task{this, message}};
    // 分发协议消息到 V8 Inspector
    isolate_->RequestInterrupt(
        [](v8::Isolate* isolate, void* data) {
          const auto* task{static_cast<Task*>(data)};
          task->Run();
          delete task;
        },
        task);
  } else {
    // 将 QString 转换为 UTF-8 编码的字节数组
    const QByteArray utf8_message{message.toUtf8()};
    // 创建 StringView，传递数据指针和长度
    const auto string_view{v8_inspector::StringView(
        reinterpret_cast<const uint8_t*>(utf8_message.constData()),
        utf8_message.size())};
    v8_session_->dispatchProtocolMessage(string_view);
  }
}

void InspectorAgent::OnErrorOccurred(QAbstractSocket::SocketError error) {}

void InspectorAgent::CreateServer() {
  inspector_ = v8_inspector::V8Inspector::create(isolate_, this);
  web_socket_server_ = std::make_unique<QWebSocketServer>(
      "v8_cdp", QWebSocketServer::SslMode::NonSecureMode);
  if (web_socket_server_->listen(QHostAddress::Any, port_)) {
    connect(web_socket_server_.get(), &QWebSocketServer::newConnection, this,
            &InspectorAgent::OnFrontendConnected);
  }
}

void InspectorAgent::Dispose() {
  if (web_socket_client_) {
    web_socket_client_->close();
  }
  if (web_socket_server_) {
    web_socket_server_->close();
  }

  connected_ = false;
  waiting_debug_ = false;
  paused_debug_ = false;

  v8_session_.reset();
  inspector_.reset();
}

void InspectorAgent::AddContext(const v8::Local<v8::Context> context,
                                const std::string& name) const {
  const v8_inspector::StringView context_name{
      reinterpret_cast<const uint8_t*>(name.data()), name.length()};
  inspector_->contextCreated(
      v8_inspector::V8ContextInfo{context, 1, context_name});
}

void InspectorAgent::RemoveContext(const v8::Local<v8::Context> context) const {
  inspector_->contextDestroyed(context);
}

void InspectorAgent::runMessageLoopOnPause(int context_group_id) {
  if (running_nested_loop_) {
    return;
  }
  running_nested_loop_ = true;
  paused_debug_ = true;

  v8_debug_runner_ = std::make_unique<V8DebugRunner>(isolate_, this);
  v8_debug_runner_->exec();
  v8_debug_runner_.reset();

  running_nested_loop_ = false;
}

void InspectorAgent::quitMessageLoopOnPause() {
  if (v8_debug_runner_) {
    v8_debug_runner_->quit();
  }
  paused_debug_ = false;
}

void InspectorAgent::runIfWaitingForDebugger(int context_group_id) {
  waiting_debug_ = false;
}

void InspectorAgent::sendResponse(
    int callId,
    std::unique_ptr<v8_inspector::StringBuffer> buffer) {
  if (!web_socket_client_) {
    return;
  }

  const auto& string_view = buffer->string();
  QString message;

  if (string_view.is8Bit()) {
    // 8位字符串：直接从 Latin-1/UTF-8 构造
    message = QString::fromUtf8(
        reinterpret_cast<const char*>(string_view.characters8()),
        string_view.length());
  } else {
    // 16位字符串：从 UTF-16 构造
    message = QString::fromUtf16(
        reinterpret_cast<const char16_t*>(string_view.characters16()),
        string_view.length());
  }

  web_socket_client_->sendTextMessage(message);
}

void InspectorAgent::sendNotification(
    std::unique_ptr<v8_inspector::StringBuffer> buffer) {
  if (!web_socket_client_) {
    return;
  }

  const auto& string_view = buffer->string();
  QString message;

  if (string_view.is8Bit()) {
    // 8位字符串：直接从 Latin-1/UTF-8 构造
    message = QString::fromUtf8(
        reinterpret_cast<const char*>(string_view.characters8()),
        string_view.length());
  } else {
    // 16位字符串：从 UTF-16 构造
    message = QString::fromUtf16(
        reinterpret_cast<const char16_t*>(string_view.characters16()),
        string_view.length());
  }

  web_socket_client_->sendTextMessage(message);
}

void InspectorAgent::flushProtocolNotifications() {}

}  // namespace qtv8
