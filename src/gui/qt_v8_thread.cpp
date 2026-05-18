#include "src/gui/qt_v8_thread.h"

#include "src/gui/QtV8GUI.h"
#include "src/gui/v8_runner.h"

namespace qtv8 {

QtV8Thread::QtV8Thread(QtV8GUI* gui)
    : QThread{nullptr}, gui_{gui}, v8_runner_{std::make_unique<V8Runner>(gui)} {
  setObjectName("v8_runner_thread");
  v8_runner_->moveToThread(this);
}

QtV8Thread::~QtV8Thread() {
  v8_runner_->TerminateExecution();
  wait();
}

void QtV8Thread::run() {
  v8_runner_->Init();
  v8_runner_->RunLoop();
}

void QtV8Thread::QuitRunner() const {
  v8_runner_->SlotQuit();
}

void QtV8Thread::EnableDebug() const {
  v8_runner_->EnableDebug();
}

V8Runner* QtV8Thread::GetRunner() const {
  return v8_runner_.get();
}

QtWsThread::QtWsThread(QtV8GUI* gui) : QThread{nullptr}, gui_{gui} {}
QtWsThread::~QtWsThread() = default;

void QtWsThread::OnFrontendConnected() {
  DCODE({ std::cout << "V8Runner::OnFrontendConnected" << std::endl; });
}
void QtWsThread::OnFrontendDisconnected() {
  DCODE({ std::cout << "V8Runner::OnFrontendDisconnected" << std::endl; });
}
void QtWsThread::OnTextMessageReceived(const QString& message) {
  DCODE({ std::cout << "V8Runner::OnTextMessageReceived" << std::endl; });
}
void QtWsThread::OnErrorOccurred(QAbstractSocket::SocketError error) {
  DCODE({ std::cout << "V8Runner::OnErrorOccurred" << std::endl; });
}

void QtWsThread::run() {
  QThread::run();
}

}  // namespace qtv8
