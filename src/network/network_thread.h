#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "base/callback.h"
#include "base/config.h"

struct uv_loop_s;
typedef struct uv_loop_s uv_loop_t;

namespace net {

// ===========================================================================
// NetworkThread —— 网络服务线程
// ===========================================================================
//
// 一条独立线程 + 一个私有 libuv 事件循环。所有 socket / TLS / HTTP2 的
// I/O 与协议解析都在该线程上串行执行，避免和宿主（Node/V8 isolate 线程、
// UI 线程等）争抢事件循环。
//
// 线程规则：
//   * Start()/Stop() 可在任意线程调用，均幂等。
//   * PostTask()/PostDelayedTask() 可在任意线程调用，任务在循环线程执行。
//   * loop() 只能在循环线程内使用。
//
// 生命周期：Stop() 会先让循环线程执行完当前任务，再关闭全部 uv 句柄、
// 退出 uv_run 并 join；此后的 PostTask 会被丢弃。
// ===========================================================================
class BASE_EXPORT NetworkThread {
 public:
  using Task = base::Callback<void()>;
  using TaskId = uint64_t;

  NetworkThread();
  ~NetworkThread();

  NetworkThread(const NetworkThread&) = delete;
  NetworkThread& operator=(const NetworkThread&) = delete;

  // 启动线程，成功返回 true；重复调用返回当前是否在运行。
  bool Start();
  // 停止线程并等待退出。返回后不会再执行任何任务。
  void Stop();

  [[nodiscard]] bool IsRunning() const;
  // 当前线程是否就是循环线程。
  [[nodiscard]] bool IsCurrentThread() const;

  // 投递任务到循环线程。未启动/已停止时任务被丢弃。
  void PostTask(Task task);
  // 延时任务（毫秒），返回可用于取消的 id；失败返回 0。
  TaskId PostDelayedTask(Task task, uint64_t delay_ms);
  // 取消延时任务（可在任意线程调用）。
  void CancelDelayedTask(TaskId id);

  // 仅供循环线程内部使用。
  [[nodiscard]] uv_loop_t* loop() const;

  struct Impl;

 private:
  std::unique_ptr<Impl> impl_;
};

}  // namespace net
