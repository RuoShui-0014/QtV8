#pragma once

#include "dao/base/config.h"
#include "run_loop/task_runner.h"
#include "uv.h"

namespace uv {

class SequenceManager;

class BASE_EXPORT RunLoop final : public dao::base::ThreadSafeRefCounter<RunLoop> {
  uv_loop_t* uv_loop_{};
  uv_async_t* uv_async_{};
  // 默认构造函数自己 new 出 uv_loop_；外部传入 loop 的构造函数不拥有它。
  bool owns_uv_loop_{false};
  dao::base::RefCounter<SequenceManager> sequence_manager_;
  dao::base::RefCounter<TaskRunner> task_runner_;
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

  dao::base::RefCounter<TaskRunner> GetDefaultTaskRunner();
  dao::base::RefCounter<TaskRunner> CreateTaskRunner();
};

}  // namespace uv
