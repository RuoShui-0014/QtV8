#include "run_loop/run_loop.h"

#include "base/ref_counter.h"
#include "run_loop/sequence_manager.h"
#include "run_loop/task_runner.h"
#include "spdlog/spdlog.h"
#include "uv.h"

namespace uv {

RunLoop::RunLoop()
    : uv_loop_{new uv_loop_t{}},
      uv_async_{new uv_async_t{}},
      sequence_manager_{new SequenceManager{uv_loop_}} {
  uv_loop_init(uv_loop_);
  uv_async_init(uv_loop_, uv_async_, [](uv_async_t* handle) {
    auto* sequence_manager{reinterpret_cast<SequenceManager*>(handle->data)};
    if (sequence_manager) {
      sequence_manager->RunTasks();
    }
  });
  uv_async_->data = sequence_manager_.get();
  sequence_manager_->SetAsyncHandle(uv_async_);
  task_runner_ = CreateTaskRunner();
}

RunLoop::RunLoop(uv_loop_t* uv_loop)
    : uv_loop_{uv_loop},
      uv_async_{new uv_async_t{}},
      sequence_manager_{new SequenceManager{uv_loop}} {
  uv_async_init(uv_loop_, uv_async_, [](uv_async_t* handle) {
    auto* sequence_manager{reinterpret_cast<SequenceManager*>(handle->data)};
    if (sequence_manager) {
      sequence_manager->RunTasks();
    }
  });
  uv_async_->data = sequence_manager_.get();
  sequence_manager_->SetAsyncHandle(uv_async_);
  task_runner_ = CreateTaskRunner();
}

RunLoop::RunLoop(const RunLoop& run_loop)
    : uv_loop_{run_loop.uv_loop_},
      uv_async_{run_loop.uv_async_},
      sequence_manager_{run_loop.sequence_manager_},
      task_runner_{run_loop.task_runner_},
      is_nestable_{true} {}

RunLoop::~RunLoop() {
  if (is_nestable_) {
    return;
  }

  // 关闭任务管理器：停止定时器并丢弃未完成任务，避免回调悬垂。
  sequence_manager_->Shutdown();
  uv_async_->data = nullptr;

  uv_stop(uv_loop_);
  uv_walk(
      uv_loop_,
      [](uv_handle_t* handle, void* arg) {
        if (!uv_is_closing(handle)) {
          uv_close(handle, nullptr);
        }
      },
      nullptr);

  int result{0};
  do {
    result = uv_run(uv_loop_, UV_RUN_NOWAIT);
  } while (result);

  result = uv_loop_close(uv_loop_);
  if (result == UV_EBUSY) {
    SPDLOG_WARN("loop still has active handles.");
  }
}

void RunLoop::Run() {
  uv_run(uv_loop_, UV_RUN_DEFAULT);
}

void RunLoop::Stop() {
  task_runner_->PostTask([this]() { uv_stop(uv_loop_); }, uv::TaskRunner::kLow);
}

void RunLoop::EnterNestedLoop() {
  if (sequence_manager_) {
    sequence_manager_->EnterNestedRun();
  }
}

void RunLoop::ExitNestedLoop() {
  if (sequence_manager_) {
    sequence_manager_->ExitNestedRun();
  }
}

base::RefCounter<TaskRunner> RunLoop::GetDefaultTaskRunner() {
  return task_runner_;
}

base::RefCounter<TaskRunner> RunLoop::CreateTaskRunner() {
  if (uv_loop_) {
    return new TaskRunner{uv_loop_, uv_async_, sequence_manager_};
  }
  return {};
}

}  // namespace uv
