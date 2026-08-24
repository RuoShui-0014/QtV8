#pragma once

#include <memory>
#include <thread>

#include "base/ref_counter.h"
#include "embedder/inspector_agent.h"
#include "network/websocket_server.h"
#include "run_loop/run_loop.h"
#include "run_loop/task_runner.h"

namespace embd {

class InspectorAgent;

struct AgentInfo {
  int port;
  int client_id;
  InspectorAgent* agent;
};

class InspectorServer : public base::ThreadSafeRefCounter<InspectorServer> {
 protected:
  std::unique_ptr<net::WebSocketServer> server_;
  base::RefCounter<uv::RunLoop> run_loop_;
  std::jthread thread_;
  AgentInfo agent_info_;

 public:
  explicit InspectorServer(int port);
  ~InspectorServer();

  base::RefCounter<uv::TaskRunner> GetTaskRunner();
  void Start();
  void Stop();

  void RegisterAgent(InspectorAgent* agent) { agent_info_.agent = agent; }
  void UnregisterAgent() { agent_info_.agent = nullptr; }

  // WebSocket → Inspector
  void OnConnected(int client_id);
  void OnDisconnected(int client_id);
  void OnReceived(int client_id, std::string message);
  void OnSend(int client_id, std::string message) const;
};

}  // namespace embd
