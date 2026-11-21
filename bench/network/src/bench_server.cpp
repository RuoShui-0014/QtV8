// 极简 libuv HTTP/1.1 服务器：固定响应体、keep-alive、无日志，用于网络库基准。
// 用法：bench_server.exe [--port=0] [--body=2]
#include <uv.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace {

std::string g_response;
uv_loop_t g_loop;
uv_tcp_t g_server;

struct Conn {
  uv_tcp_t tcp{};
  uv_write_t write{};
  std::string request_buffer;
  std::vector<char> read_buffer;
  bool writing{false};
};

void CloseConn(Conn* conn);

void OnWrite(uv_write_t* request, int status) {
  auto* conn = static_cast<Conn*>(request->data);
  conn->writing = false;
  if (status < 0) {
    CloseConn(conn);
    return;
  }
  // 处理可能已经到达的 pipelined 请求。
  size_t end = conn->request_buffer.find("\r\n\r\n");
  if (end != std::string::npos && !conn->writing) {
    conn->request_buffer.erase(0, end + 4);
    conn->writing = true;
    uv_buf_t buffer{};
    buffer.base = const_cast<char*>(g_response.data());
    buffer.len = static_cast<decltype(buffer.len)>(g_response.size());
    if (uv_write(&conn->write, reinterpret_cast<uv_stream_t*>(&conn->tcp),
                 &buffer, 1, OnWrite) != 0) {
      conn->writing = false;
      CloseConn(conn);
    }
  }
}

void OnClose(uv_handle_t* handle) {
  delete static_cast<Conn*>(handle->data);
}

void CloseConn(Conn* conn) {
  if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&conn->tcp))) {
    uv_close(reinterpret_cast<uv_handle_t*>(&conn->tcp), OnClose);
  }
}

void OnAlloc(uv_handle_t* handle, size_t /*suggested*/, uv_buf_t* buffer) {
  auto* conn = static_cast<Conn*>(handle->data);
  buffer->base = conn->read_buffer.data();
  buffer->len = static_cast<decltype(buffer->len)>(conn->read_buffer.size());
}

void TryRespond(Conn* conn);

void OnRead(uv_stream_t* stream, ssize_t nread, const uv_buf_t* buffer) {
  auto* conn = static_cast<Conn*>(stream->data);
  if (nread > 0) {
    conn->request_buffer.append(buffer->base, static_cast<size_t>(nread));
    TryRespond(conn);
    return;
  }
  if (nread < 0) {
    CloseConn(conn);
  }
}

void TryRespond(Conn* conn) {
  if (conn->writing) {
    return;
  }
  size_t end = conn->request_buffer.find("\r\n\r\n");
  if (end == std::string::npos) {
    return;
  }
  // 丢弃请求（服务器不关心 URL），响应固定内容。
  conn->request_buffer.erase(0, end + 4);
  conn->writing = true;
  uv_buf_t buffer{};
  buffer.base = const_cast<char*>(g_response.data());
  buffer.len = static_cast<decltype(buffer.len)>(g_response.size());
  const int result = uv_write(&conn->write,
                              reinterpret_cast<uv_stream_t*>(&conn->tcp),
                              &buffer, 1, OnWrite);
  if (result != 0) {
    conn->writing = false;
    CloseConn(conn);
  }
}

void OnConnection(uv_stream_t* server, int status) {
  if (status < 0) {
    return;
  }
  auto* conn = new Conn();
  conn->read_buffer.resize(64 * 1024);
  uv_tcp_init(&g_loop, &conn->tcp);
  conn->tcp.data = conn;
  conn->write.data = conn;
  if (uv_accept(server, reinterpret_cast<uv_stream_t*>(&conn->tcp)) != 0) {
    uv_close(reinterpret_cast<uv_handle_t*>(&conn->tcp), OnClose);
    return;
  }
  uv_tcp_nodelay(&conn->tcp, 1);
  uv_read_start(reinterpret_cast<uv_stream_t*>(&conn->tcp), OnAlloc, OnRead);
}

int ArgInt(int argc, char** argv, const char* name, int fallback) {
  const std::string prefix = std::string("--") + name + "=";
  for (int i = 1; i < argc; ++i) {
    if (std::strncmp(argv[i], prefix.c_str(), prefix.size()) == 0) {
      return std::atoi(argv[i] + prefix.size());
    }
  }
  return fallback;
}

}  // namespace

int main(int argc, char** argv) {
  const int port = ArgInt(argc, argv, "port", 0);
  const int body_size = ArgInt(argc, argv, "body", 2);

  std::string body(static_cast<size_t>(body_size), 'x');
  g_response = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: " +
               std::to_string(body.size()) +
               "\r\nConnection: keep-alive\r\n\r\n" + body;

  uv_loop_init(&g_loop);
  uv_tcp_init(&g_loop, &g_server);
  g_server.data = nullptr;
  uv_tcp_nodelay(&g_server, 0);

  sockaddr_in address{};
  uv_ip4_addr("127.0.0.1", port, &address);
  int result = uv_tcp_bind(&g_server, reinterpret_cast<const sockaddr*>(&address), 0);
  if (result != 0) {
    std::fprintf(stderr, "bind failed: %s\n", uv_strerror(result));
    return 1;
  }
  result = uv_listen(reinterpret_cast<uv_stream_t*>(&g_server), 1024, OnConnection);
  if (result != 0) {
    std::fprintf(stderr, "listen failed: %s\n", uv_strerror(result));
    return 1;
  }

  sockaddr_storage local{};
  int length = sizeof(local);
  uv_tcp_getsockname(&g_server, reinterpret_cast<sockaddr*>(&local), &length);
  const int actual_port = ntohs(reinterpret_cast<sockaddr_in*>(&local)->sin_port);
  std::printf("PORT %d\n", actual_port);
  std::fflush(stdout);

  uv_run(&g_loop, UV_RUN_DEFAULT);
  uv_loop_close(&g_loop);
  return 0;
}
