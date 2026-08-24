#include "gui/qt_v8_thread.h"

#include "gui/QtV8GUI.h"
#include "gui/run_manager.h"

namespace qtv8 {

QtV8Thread::QtV8Thread(QtV8GUI* gui)
    : QThread{gui}, gui_{gui}, run_manager_{std::make_unique<RunManager>(gui)} {
  setObjectName("v8_runner_thread");
}

QtV8Thread::~QtV8Thread() {
  run_manager_->TerminateExecution();
  wait();
}

void QtV8Thread::run() {
  run_manager_->Init();
  run_manager_->RunLoop();
}

void QtV8Thread::Quit() const {
  run_manager_->Quit();
}

base::RefCounter<uv::TaskRunner> QtV8Thread::GetTaskRunner() {
  return run_manager_->GetTaskRunner();
}

RunManager* QtV8Thread::GetRunManager() const {
  return run_manager_.get();
}

}  // namespace qtv8
