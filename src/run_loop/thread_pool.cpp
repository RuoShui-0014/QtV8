#include "run_loop/thread_pool.h"

#include "uv.h"

namespace uv {

struct ThreadPoolTaskData {
  uv_work_t uv_work;
  dao::base::Callback<void()> thread_pool_task;
  dao::base::Callback<void()> callback_task;
};

void ThreadPoolWorkCallback(uv_work_t* handle) {
  auto* task{reinterpret_cast<ThreadPoolTaskData*>(handle)};
  task->thread_pool_task();
}

void ThreadPoolWorkCallback(uv_work_t* handle, int /*status*/) {
  auto* task{reinterpret_cast<ThreadPoolTaskData*>(handle)};
  if (task->callback_task) {
    task->callback_task();
  }
  delete task;
}

ThreadPool::ThreadPool() = default;

ThreadPool::~ThreadPool() = default;

ThreadPool& ThreadPool::GetInstance() {
  static ThreadPool g_thread_pool;
  return g_thread_pool;
}

void ThreadPool::PostTask(uv_loop_t* uv_loop,
                          dao::base::Callback<void()> thread_pool_task,
                          dao::base::Callback<void()> callback_task) {
  auto task{std::make_unique<ThreadPoolTaskData>()};
  task->uv_work.data = task.get();
  task->thread_pool_task = std::move(thread_pool_task);
  task->callback_task = std::move(callback_task);
  uv_queue_work(uv_loop, &task->uv_work, ThreadPoolWorkCallback,
                ThreadPoolWorkCallback);
  task.release();
}

}  // namespace uv
