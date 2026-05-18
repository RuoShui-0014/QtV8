#pragma once

#include <QThread>
#include <QWebSocket>
#include <QWebSocketServer>

#include "src/base/safe_ptr.h"

namespace qtv8 {

class QtV8GUI;
class V8Runner;

class QtV8Thread final : public QThread {
  Q_OBJECT

 public:
  explicit QtV8Thread(QtV8GUI* gui = nullptr);
  ~QtV8Thread() override;

  void QuitRunner() const;
  void EnableDebug() const;
  V8Runner* GetRunner() const;

 protected:
  void run() override;

 private:
  dao::base::SafePtr<QtV8GUI> gui_;
  std::unique_ptr<V8Runner> v8_runner_;
};

class QtWsThread final : public QThread {
  Q_OBJECT

 public:
  explicit QtWsThread(QtV8GUI* gui = nullptr);
  ~QtWsThread() override;

 public slots:
  void OnFrontendConnected();
  void OnFrontendDisconnected();
  void OnTextMessageReceived(const QString& message);
  void OnErrorOccurred(QAbstractSocket::SocketError error);

 protected:
  void run() override;

 private:
  dao::base::SafePtr<QtV8GUI> gui_;
  std::unique_ptr<QWebSocketServer> web_socket_server_;
  QWebSocket* web_socket_client_{};
};

}  // namespace qtv8
