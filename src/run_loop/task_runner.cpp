#include "run_loop/task_runner.h"

#include "uv.h"

namespace uv {

TaskRunner::TaskRunner(
    uv_loop_t* uv_loop,
    uv_async_t* uv_async,
    const dao::base::RefCounter<SequenceManager>& sequence_manager)
    : uv_loop_{uv_loop},
      uv_async_{uv_async},
      sequence_manager_{sequence_manager} {}

TaskRunner::~TaskRunner() = default;

void TaskRunner::CancelTimer(int64_t timer_id) {
  sequence_manager_->CancelTimer(timer_id);
}

}  // namespace uv
