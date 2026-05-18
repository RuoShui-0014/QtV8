#pragma once

#include <v8-inspector.h>
#include <v8.h>

#include <QWebSocket>
#include <QWebSocketServer>
#include <deque>
#include <memory>

namespace qtv8 {

class V8DebugRunner;
class V8Runner;

class InspectorAgent final : public QObject,
                             public v8_inspector::V8InspectorClient,
                             public v8_inspector::V8Inspector::Channel {
  v8::Isolate* isolate_{};
  V8Runner* v8_runner_{};
  std::unique_ptr<V8DebugRunner> v8_debug_runner_;
  std::unique_ptr<QWebSocketServer> web_socket_server_;
  QWebSocket* web_socket_client_;
  int port_{10001};

  bool connected_{false};
  bool waiting_debug_{true};
  bool paused_debug_{false};
  bool running_nested_loop_{false};

  std::unique_ptr<v8_inspector::V8Inspector> inspector_;
  std::unique_ptr<v8_inspector::V8InspectorSession> v8_session_;

  Q_OBJECT
 public:
  explicit InspectorAgent(V8Runner* v8_runner, int port);
  ~InspectorAgent() override;

 public slots:
  void OnFrontendConnected();
  void OnFrontendDisconnected();
  // WebSocket → Inspector
  void OnTextMessageReceived(const QString& message);
  void OnErrorOccurred(QAbstractSocket::SocketError error);

 public:
  void CreateServer();
  void AddContext(v8::Local<v8::Context> context,
                  const std::string& name) const;
  void RemoveContext(v8::Local<v8::Context> context) const;
  void Dispose();

  /* v8_inspector::V8InspectorClient override */
  void runMessageLoopOnPause(int context_group_id) override;
  void quitMessageLoopOnPause() override;
  void runIfWaitingForDebugger(int context_group_id) override;

  /* v8_inspector::V8Inspector::Channel override */
  void sendResponse(
      int callId,
      std::unique_ptr<v8_inspector::StringBuffer> message) override;
  void sendNotification(
      std::unique_ptr<v8_inspector::StringBuffer> message) override;
  void flushProtocolNotifications() override;
};

}  // namespace qtv8
