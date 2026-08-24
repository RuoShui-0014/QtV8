#include "embedder/inspector_server.h"

#include <spdlog/spdlog.h>

#include "run_loop/task_runner.h"

#ifdef OS_WIN
#include <Windows.h>
#endif

namespace embd {

InspectorServer::InspectorServer(const int port) {
  agent_info_.port = port;
  SPDLOG_TRACE("Inspector server create.");
}

InspectorServer::~InspectorServer() {
  SPDLOG_TRACE("Inspector server delete.");
}

void InspectorServer::Start() {
  thread_ = std::jthread([this] {
#ifdef OS_WIN
    SetThreadDescription(GetCurrentThread(), L"inspector_server");
#endif
    run_loop_ = base::RefCounter<uv::RunLoop>(new uv::RunLoop{});

    server_ = std::make_unique<net::WebSocketServer>();
    server_->SetOnOpen([this](int id) { this->OnConnected(id); });
    server_->SetOnMessage([this](int id, const net::WebSocketMessage& msg) {
      this->OnReceived(id, msg.AsString());
    });
    server_->SetOnClose(
        [this](int id, uint16_t code, const std::string& reason) {
          this->OnDisconnected(id);
        });
    if (!server_->Listen(run_loop_->GetLoop(), agent_info_.port, "127.0.0.1")) {
      SPDLOG_ERROR("[WS] Failed to listen on port {}", agent_info_.port);
      return;
    }
    SPDLOG_TRACE("[WS] Listening on ws://127.0.0.1:{}", agent_info_.port);

    run_loop_->Run();
    run_loop_.reset();
  });
}

void InspectorServer::Stop() {
  if (!run_loop_) {
    return;
  }
  GetTaskRunner()->PostTask(
      [this] {
        agent_info_.agent = nullptr;
        server_->Stop();
        run_loop_->Stop();
      },
      uv::TaskRunner::kHigh);
}

base::RefCounter<uv::TaskRunner> InspectorServer::GetTaskRunner() {
  if (!run_loop_) {
    return {};
  }
  return run_loop_->GetDefaultTaskRunner();
}

void InspectorServer::OnConnected(int client_id) {
  if (server_ && agent_info_.agent) {
    agent_info_.client_id = client_id;
    agent_info_.agent->OnConnected();
  }
}

void InspectorServer::OnDisconnected(int client_id) {
  // 仅当所有客户端都断开时才通知 agent（停止 V8 调试会话）。
  // 注意：WebSocketServer 在 on_close 回调之后才 RemoveClient，因此此时
  // GetClientCount() 仍包含当前断开的连接，用 <= 1 判断是否为最后一个。
  // 若仍有其他连接存活（如 DevTools 探测/重连产生的额外连接），保持会话，
  // 避免误停导致后续调试无响应。
  if (!agent_info_.agent) {
    return;
  }
  if (server_ && server_->GetClientCount() <= 1) {
    agent_info_.agent->OnDisconnected();
  }
  if (agent_info_.client_id == client_id) {
    agent_info_.client_id = 0;
  }
}

void InspectorServer::OnReceived(int client_id, std::string message) {
  if (!agent_info_.agent) {
    return;
  }
  if (server_ && agent_info_.agent) {
    agent_info_.agent->OnReceived(message);
  }
}

// 发送给所有已连接客户端，而非仅最新连接的 client_id。
// 旧实现用 agent_info_.client_id 单发：一旦该连接断开（client_id 未清理），
// WebSocketServer::Send 的 FindWsi 失败会静默丢弃所有响应，导致 DevTools
// 控制台求值结果"不显示，需额外操作才刷新"。
void InspectorServer::OnSend(int client_id, std::string message) const {
  if (!run_loop_) {
    return;
  }
  run_loop_->GetDefaultTaskRunner()->PostTask(
      [this, message = std::move(message)]() { server_->Broadcast(message); },
      uv::TaskRunner::kHigh);
}

}  // namespace embd
