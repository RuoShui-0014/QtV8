#pragma once

#include <QThread>

#include "dao/base/raw_ptr.h"
#include "ref_counter.h"
#include "task_runner.h"

namespace qtv8 {

class QtV8GUI;
class RunManager;

class QtV8Thread final : public QThread {
  Q_OBJECT

 public:
  explicit QtV8Thread(QtV8GUI* gui = nullptr);
  ~QtV8Thread() override;

  void Quit() const;
  dao::base::RefCounter<uv::TaskRunner> GetTaskRunner();
  RunManager* GetRunManager() const;

 protected:
  void run() override;

 private:
  dao::base::RawPtr<QtV8GUI> gui_;
  std::unique_ptr<RunManager> run_manager_;
};

}  // namespace qtv8
