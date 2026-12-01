#pragma once

#include "dao-base/callback.h"
#include "dao-base/config.h"
#include "uv.h"

namespace uv {

class BASE_EXPORT ThreadPool final {
 public:
  ~ThreadPool();

  static ThreadPool& GetInstance();

  void PostTask(uv_loop_t* uv_loop,
                dao::base::Callback<void()> thread_pool_task,
                dao::base::Callback<void()> callback_task = {});

 private:
  ThreadPool();
};

}  // namespace uv
