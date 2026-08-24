#include "embedder/inspector_agent.h"

#include <cstddef>

#include "embedder/inspector_server.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"
#include "simdutf/implementation.h"
#include "spdlog/spdlog.h"

namespace embd {

InspectorAgent::InspectorAgent(v8::Isolate* isolate,
                               v8::Local<v8::Context> context,
                               uv::RunLoop& run_loop,
                               const int port)
    : isolate_{isolate},
      run_loop_{base::RefCounter<uv::RunLoop>(new uv::RunLoop{run_loop})} {
  SPDLOG_INFO("Inspector agent create.");
  server_ = base::RefCounter<InspectorServer>(new InspectorServer{port});
  server_->RegisterAgent(this);
  server_->Start();

  inspector_ = v8_inspector::V8Inspector::create(isolate_, this);
  const v8::Local<v8::Context> default_context{context};
  default_context_.Reset(isolate_, default_context);
  AddContext(default_context, "default");
  v8_session_ = inspector_->connect(
      1, this, v8_inspector::StringView{},
      v8_inspector::V8Inspector::ClientTrustLevel::kFullyTrusted,
      v8_inspector::V8Inspector::SessionPauseState::kNotWaitingForDebugger);
}

InspectorAgent::~InspectorAgent() {
  Dispose();
  SPDLOG_INFO("Inspector agent delete.");
}

void InspectorAgent::OnConnected() {
  Enqueue(OpType::kConnect, {});
}

void InspectorAgent::OnDisconnected() {
  Enqueue(OpType::kDisconnect, {});
}

void InspectorAgent::OnReceived(std::string message) {
  Enqueue(OpType::kMessage, std::move(message));
}

void InspectorAgent::Enqueue(OpType type, std::string message) {
  {
    std::lock_guard lock{pending_mutex_};
    pending_ops_.push_back({type, std::move(message)});
  }
  WakeUp();
}

// 唤醒 isolate 线程处理待处理操作：
//  - run_loop PostTask：isolate 空闲（waiting in uv_run）时可靠送达；
//  - RequestInterrupt：打断正在执行的 JS（长任务），使调试器消息（如
//    Debugger.pause / setBreakpointByUrl / Runtime.evaluate）能及时处理。
// 两条路径都会执行 PumpPendingOps()，其幂等（队列 swap 清空），无重复处理。
void InspectorAgent::WakeUp() {
  if (running_nested_loop_.load()) {
    // 调试暂停中：唤醒 runMessageLoopOnPause 的条件变量等待，让嵌套循环
    // 立即处理新入队的消息。无需 PostTask / RequestInterrupt（前者在
    // nested_pause_ 下被跳过，后者会打断暂停状态）。
    pause_cv_.notify_one();
    return;
  }
  if (!run_loop_) {
    return;
  }
  run_loop_->GetDefaultTaskRunner()->PostTask([this]() { PumpPendingOps(); },
                                              uv::TaskRunner::kHigh);
  if (!waiting_for_resume_) {
    isolate_->RequestInterrupt(
        [](v8::Isolate* isolate, void* data) {
          auto* ref{static_cast<InspectorAgent*>(data)};
          ref->PumpPendingOps();
        },
        this);
  }
}

bool InspectorAgent::HasPendingOps() {
  std::lock_guard lock{pending_mutex_};
  return !pending_ops_.empty();
}

void InspectorAgent::PumpPendingOps() {
  std::deque<PendingOp> ops;
  {
    std::lock_guard lock{pending_mutex_};
    ops.swap(pending_ops_);
  }
  if (ops.empty()) {
    return;
  }

  v8::HandleScope handle_scope{isolate_};
  for (auto& op : ops) {
    switch (op.type) {
      case OpType::kConnect: {
        connected_ = true;
        // 重建 session 但避免跳过第一个 debugger：
        // 1) 先创建新 session 并 Debugger.enable——新 session 接受暂停，同时 V8
        //    会向新 session（DevTools）重新发送所有已加载脚本的 scriptParsed，
        //    使 DevTools 能看到脚本（否则复用已 enable 的旧 session
        //    不会重发）。
        // 2) 再替换旧 session——旧 session 析构触发 V8Debugger::disable() 时，
        //    因新 session 已接受暂停，不会调用 quitMessageLoopOnPause，脚本在
        //    第一个 debugger 的暂停得以保留，不被自动 resume。
        std::unique_ptr<v8_inspector::V8InspectorSession> new_session{
            inspector_->connect(
                1, this, v8_inspector::StringView{},
                v8_inspector::V8Inspector::ClientTrustLevel::kFullyTrusted,
                v8_inspector::V8Inspector::SessionPauseState::
                    kNotWaitingForDebugger)};
        if (new_session) {
          std::string first_debug1{reinterpret_cast<const char*>(
              u8"{\"id\":1,\"method\":\"Debugger.enable\"}")};
          new_session->dispatchProtocolMessage(v8_inspector::StringView{
              reinterpret_cast<const uint8_t*>(first_debug1.c_str()),
              first_debug1.length()});
          v8_session_ = std::move(new_session);
        }
        break;
      }
      case OpType::kDisconnect: {
        connected_ = false;
        waiting_for_frontend_ = false;
        waiting_for_resume_ = false;
        break;
      }
      case OpType::kMessage: {
        DispatchDCPMessage(v8_inspector::StringView{
            reinterpret_cast<const uint8_t*>(op.message.data()),
            op.message.size()});
        break;
      }
    }
  }

  // DevTools Console 的 REPL 求值（replMode:true）以及 awaitPromise:true 的
  // evaluate 都依赖 Promise 的 .then 回调，其排入 microtask 队列
  if (isolate_) {
    isolate_->PerformMicrotaskCheckpoint();
  }
}

void InspectorAgent::Dispose() {
  if (server_) {
    server_->Stop();
    server_.reset();
  }
  connected_ = false;
  waiting_for_resume_ = false;
  waiting_for_frontend_ = false;
  if (v8_session_) {
    v8_session_->stop();
    v8_session_.reset();
  }
  inspector_.reset();
}

void InspectorAgent::AddContext(const v8::Local<v8::Context> context,
                                const std::string& name) const {
  if (inspector_.get() == nullptr) {
    return;
  }

  const v8_inspector::StringView context_name{
      reinterpret_cast<const uint8_t*>(name.data()), name.length()};
  inspector_->contextCreated(
      v8_inspector::V8ContextInfo{context, 1, context_name});
}

v8::Local<v8::Context> InspectorAgent::ensureDefaultContextInGroup(
    int context_group_id) {
  // Runtime.evaluate 等协议命令未显式指定 contextId 时，V8 inspector 会调用
  // 此回调获取 contextGroup 的默认执行上下文。V8InspectorClient 默认实现
  // 返回空 context，导致 "Cannot find default execution context"。
  return v8::Local<v8::Context>::New(isolate_, default_context_);
}

void InspectorAgent::RemoveContext(const v8::Local<v8::Context> context) const {
  if (inspector_.get() == nullptr) {
    return;
  }

  inspector_->contextDestroyed(context);
}

void InspectorAgent::DispatchDCPMessage(
    const v8_inspector::StringView& message) const {
  if (v8_session_) {
    v8_session_->dispatchProtocolMessage(message);
  }
}

void InspectorAgent::runMessageLoopOnPause(int context_group_id) {
  if (running_nested_loop_) {
    return;
  }
  running_nested_loop_ = true;
  waiting_for_resume_ = true;

  // 调试暂停发生在 SequenceManager::RunTasks() 内部，外层 in_run_tasks_ 仍为
  // true。若不重置，嵌套事件循环期间投递的调试器消息会被 RunTasks 的重入
  // 保护挡住而永远无法处理（devtools 联调无反应）。进入嵌套循环前重置该
  // 标志，退出时恢复。
  run_loop_->EnterNestedLoop();

  // 条件变量等待/唤醒模型（替代原 sleep_for 轮询）：
  // - 生产者：WebSocket 线程（InspectorServer 的 jthread）收到 DevTools
  //   消息后 Enqueue → WakeUp()，暂停期间（running_nested_loop_ == true）
  //   直接 notify 本条件变量，无需 PostTask / RequestInterrupt。
  // - 消费者：本线程用条件变量等待，被唤醒后 PumpPendingOps() 处理
  //   resume / evaluate / setBreakpoint 等协议命令。
  // 谓词同时检查 waiting_for_resume_（quitMessageLoopOnPause 通知的 resume）
  // 与队列非空（HasPendingOps），保证唤醒不丢失、无忙循环。
  // uv_run(UV_RUN_NOWAIT) 仅用于非阻塞处理 isolate 线程 uv loop 上其他就绪
  // 的 IO 事件；SequenceManager 在嵌套期间置 nested_pause_，RunTasks() 会
  // 跳过普通任务，使 XHR onload / setTimeout 等宏任务排在当前脚本宏任务
  // 结束之后执行，而不是在脚本暂停期间触发。
  std::unique_lock pause_lock{pause_mutex_};
  while (waiting_for_resume_) {
    pause_cv_.wait(pause_lock,
                   [this] { return !waiting_for_resume_ || HasPendingOps(); });
    if (!waiting_for_resume_) {
      break;
    }
    pause_lock.unlock();
    PumpPendingOps();
    uv_run(run_loop_->GetLoop(), UV_RUN_NOWAIT);
    pause_lock.lock();
  }

  run_loop_->ExitNestedLoop();

  running_nested_loop_ = false;
}

void InspectorAgent::quitMessageLoopOnPause() {
  waiting_for_resume_ = false;
  // 唤醒嵌套循环的条件变量等待，使其经谓词检查后退出。
  pause_cv_.notify_all();
}

void InspectorAgent::runIfWaitingForDebugger(int context_group_id) {
  waiting_for_frontend_ = false;
}

void InspectorAgent::sendResponse(
    int callId,
    std::unique_ptr<v8_inspector::StringBuffer> buffer) {
  const auto string_view{buffer->string()};
  std::string message;
  if (string_view.is8Bit()) {
    message = std::string_view{
        reinterpret_cast<const char*>(string_view.characters8()),
        string_view.length()};
  } else {
    size_t length = simdutf::utf8_length_from_utf16(
        reinterpret_cast<const char16_t*>(string_view.characters16()),
        string_view.length());
    message.resize(length);
    length = simdutf::convert_utf16_to_utf8(
        reinterpret_cast<const char16_t*>(string_view.characters16()),
        string_view.length(), message.data());
  }
  server_->OnSend(0, message);
}

void InspectorAgent::sendNotification(
    std::unique_ptr<v8_inspector::StringBuffer> buffer) {
  const auto string_view{buffer->string()};
  std::string message;
  if (string_view.is8Bit()) {
    message = std::string_view{
        reinterpret_cast<const char*>(string_view.characters8()),
        string_view.length()};
  } else {
    size_t length = simdutf::utf8_length_from_utf16(
        reinterpret_cast<const char16_t*>(string_view.characters16()),
        string_view.length());
    message.resize(length);
    length = simdutf::convert_utf16_to_utf8(
        reinterpret_cast<const char16_t*>(string_view.characters16()),
        string_view.length(), message.data());
  }
  server_->OnSend(0, message);
}

void InspectorAgent::flushProtocolNotifications() {}

}  // namespace embd
