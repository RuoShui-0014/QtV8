#include "run_loop/run_loop.h"

#include "dao-base/ref_counter.h"
#include "run_loop/sequence_manager.h"
#include "run_loop/task_runner.h"
#include "spdlog/spdlog.h"
#include "uv.h"

namespace uv {

RunLoop::RunLoop()
    : uv_loop_{new uv_loop_t{}},
      uv_async_{new uv_async_t{}},
      sequence_manager_{new SequenceManager{uv_loop_}} {
  owns_uv_loop_ = true;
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

  if (!owns_uv_loop_) {
    // 外部 loop（node 模式借用 node 的事件循环）：只关掉自己的 async 句柄。
    // 绝不能对宿主的 loop 做 uv_stop / uv_walk / uv_loop_close —— 那会把 node
    // 自己的句柄一起关掉；另外句柄内存不能在这里 delete（uv_close
    // 是延迟处理的， libuv 之后还会访问它），交给进程退出时回收即可。
    if (uv_async_ &&
        !uv_is_closing(reinterpret_cast<uv_handle_t*>(uv_async_))) {
      uv_async_->data = nullptr;
      uv_unref(reinterpret_cast<uv_handle_t*>(uv_async_));
      uv_close(reinterpret_cast<uv_handle_t*>(uv_async_), nullptr);
    }
    uv_async_ = nullptr;
    return;
  }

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

  // uv_close 只把句柄从 loop 注销，不释放调用方分配的内存；这两个对象是
  // 构造函数里 new 出来的，必须在这里补 delete（外部 loop 不归本类所有）。
  delete uv_async_;
  uv_async_ = nullptr;
  if (owns_uv_loop_ && result == 0) {
    delete uv_loop_;
    uv_loop_ = nullptr;
  }
}

void RunLoop::Run() {
  uv_run(uv_loop_, UV_RUN_DEFAULT);
}

void RunLoop::Stop() {
  task_runner_->PostTask(
      [this]() {
        // 外部 loop：本类的 async 句柄一直 ref 着 node 的事件循环，Stop 时必须
        // unref + close，否则 node 进程永远不退出（以脚本文件方式跑测试会“跑完
        // 不返回”；node -e 有显式退出路径，所以看不出这个问题）。
        if (!owns_uv_loop_ && uv_async_ &&
            !uv_is_closing(reinterpret_cast<uv_handle_t*>(uv_async_))) {
          uv_unref(reinterpret_cast<uv_handle_t*>(uv_async_));
          uv_close(reinterpret_cast<uv_handle_t*>(uv_async_), nullptr);
        }
        uv_stop(uv_loop_);
      },
      uv::TaskRunner::kLow);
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

dao::base::RefCounter<TaskRunner> RunLoop::GetDefaultTaskRunner() {
  return task_runner_;
}

dao::base::RefCounter<TaskRunner> RunLoop::CreateTaskRunner() {
  if (uv_loop_) {
    return new TaskRunner{uv_loop_, uv_async_, sequence_manager_};
  }
  return {};
}

}  // namespace uv
