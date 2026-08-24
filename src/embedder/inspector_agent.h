#pragma once

#include <v8-inspector.h>
#include <v8.h>

#include <deque>
#include <mutex>

#include "base/ref_counter.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"

namespace embd {

class InspectorServer;

class InspectorAgent : public v8_inspector::V8InspectorClient,
                       public v8_inspector::V8Inspector::Channel {
 protected:
  v8::Isolate* isolate_{};
  v8::Global<v8::Context> default_context_;
  base::RefCounter<InspectorServer> server_;
  base::RefCounter<uv::RunLoop> run_loop_;

  std::unique_ptr<v8_inspector::V8Inspector> inspector_;
  std::unique_ptr<v8_inspector::V8InspectorSession> v8_session_;

  // WebSocket 线程 → isolate 线程的待处理操作队列。
  // 连接/断开/协议消息统一入队，由 PumpPendingOps() 在 isolate 线程执行，
  // 保证非暂停状态（isolate 空闲或运行中）也能可靠处理调试器消息。
  enum class OpType { kConnect, kDisconnect, kMessage };
  struct PendingOp {
    OpType type{OpType::kMessage};
    std::string message;
  };
  std::deque<PendingOp> pending_ops_;
  std::mutex pending_mutex_;

  // 调试暂停循环（runMessageLoopOnPause）的等待/唤醒原语：
  // WebSocket 线程 Enqueue 后经 WakeUp notify，isolate 线程在嵌套循环中
  // 用条件变量等待，替代原 sleep_for 忙循环轮询。
  std::mutex pause_mutex_;
  std::condition_variable pause_cv_;

  void Enqueue(OpType type, std::string message);
  void PumpPendingOps();
  void WakeUp();
  bool HasPendingOps();

 public:
  std::atomic_bool connected_{false};
  std::atomic_bool waiting_for_frontend_{false};
  std::atomic_bool running_nested_loop_{false};
  std::atomic_bool waiting_for_resume_{false};

 public:
  explicit InspectorAgent(v8::Isolate* isolate,
                          v8::Local<v8::Context> context,
                          uv::RunLoop& run_loop,
                          int port);
  ~InspectorAgent() override;

  v8::Isolate* GetIsolate() const { return isolate_; }
  void PostTask(uv::TaskLike auto task, uv::TaskRunner::Priority priorty);

  virtual void OnConnected();
  virtual void OnDisconnected();
  virtual void OnReceived(std::string message);

  void AddContext(v8::Local<v8::Context> context,
                  const std::string& name) const;
  void RemoveContext(v8::Local<v8::Context> context) const;
  void DispatchDCPMessage(const v8_inspector::StringView& message) const;
  void Dispose();

  /* v8_inspector::V8InspectorClient override */
  // V8InspectorClient: 提供默认执行上下文，供 Runtime.evaluate 等使用
  v8::Local<v8::Context> ensureDefaultContextInGroup(
      int context_group_id) override;
  void runMessageLoopOnPause(int context_group_id) override;
  void quitMessageLoopOnPause() override;
  void runIfWaitingForDebugger(int context_group_id) override;

  /* v8_inspector::V8Inspector::Channel override */
  void sendResponse(
      int callId,
      std::unique_ptr<v8_inspector::StringBuffer> message) override;
  void sendNotification(
      std::unique_ptr<v8_inspector::StringBuffer> message) override;
  void flushProtocolNotifications() override;
};

void InspectorAgent::PostTask(uv::TaskLike auto task,
                              uv::TaskRunner::Priority priorty) {
  if (!run_loop_) {
    return;
  }
  run_loop_->GetDefaultTaskRunner()->PostTask(std::move(task), priorty);
}

}  // namespace embd
