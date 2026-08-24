#pragma once

#include "base/config.h"
#include "run_loop/task_runner.h"
#include "uv.h"

namespace uv {

class SequenceManager;

class BASE_EXPORT RunLoop final : public base::ThreadSafeRefCounter<RunLoop> {
  uv_loop_t* uv_loop_{};
  uv_async_t* uv_async_{};
  base::RefCounter<SequenceManager> sequence_manager_;
  base::RefCounter<TaskRunner> task_runner_;
  bool is_nestable_{false};

 public:
  RunLoop();
  explicit RunLoop(uv_loop_t* uv_loop);
  // 用于嵌套循环
  RunLoop(const RunLoop& run_loop);
  ~RunLoop();

  void Run();
  void Stop();

  // 进入/退出嵌套事件循环（如调试器暂停）。见 SequenceManager::EnterNestedRun。
  void EnterNestedLoop();
  void ExitNestedLoop();

  uv_loop_t* GetLoop() const { return uv_loop_; }

  base::RefCounter<TaskRunner> GetDefaultTaskRunner();
  base::RefCounter<TaskRunner> CreateTaskRunner();
};

}  // namespace uv
