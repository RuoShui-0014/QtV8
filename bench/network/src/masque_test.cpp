// Minimal MASQUE CONNECT-UDP handshake probe: sends an HTTP/3 extended
// CONNECT request to a proxy and prints the response status.
#include "network/quic_client.h"
#include "network/tls_fingerprint.h"

#include <uv.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace {

struct Args {
  std::string proxy_host;
  uint16_t proxy_port{443};
  std::string target_host;
  uint16_t target_port{443};
};

bool ParseEndpoint(const std::string& text, std::string* host, uint16_t* port) {
  if (text.empty()) {
    return false;
  }
  const size_t colon = text.rfind(':');
  if (colon == std::string::npos) {
    *host = text;
    return true;
  }
  *host = text.substr(0, colon);
  *port = static_cast<uint16_t>(std::atoi(text.c_str() + colon + 1));
  return !host->empty() && *port != 0;
}

}  // namespace

int main(int argc, char** argv) {
  Args args;
  for (int i = 1; i < argc; ++i) {
    const std::string arg = argv[i];
    if (arg.rfind("--proxy=", 0) == 0) {
      ParseEndpoint(arg.substr(8), &args.proxy_host, &args.proxy_port);
    } else if (arg.rfind("--target=", 0) == 0) {
      ParseEndpoint(arg.substr(9), &args.target_host, &args.target_port);
    }
  }
  if (args.proxy_host.empty() || args.target_host.empty()) {
    std::fprintf(stderr, "--proxy=host:port --target=host:port\n");
    return 2;
  }

  uv_loop_t loop;
  uv_loop_init(&loop);
  {
    net::QuicClient client(&loop);
    net::QuicClient::Options options;
    options.host = args.proxy_host;
    options.port = args.proxy_port;
    options.method = "CONNECT";
    options.path = "/.well-known/masque/udp/" + args.target_host + "/" +
                   std::to_string(args.target_port) + "/";
    options.headers = {
        {":protocol", "connect-udp"},
        {"capsule-protocol", "?1"},
    };
    options.fingerprint = &net::tls_fingerprints::Chrome();
    bool done = false;
    bool sent = false;
    std::string received;
    options.on_datagram = net::QuicClient::DatagramCallback(
        [&](const char* data, size_t size) {
          std::printf("[masque] datagram=%.*s\n", static_cast<int>(size),
                      data);
          if (sent) {
            done = true;
          }
        });

    const uint64_t id = client.Start(
        std::move(options),
        net::QuicClient::DataCallback(
            [&](const char* data, size_t size) {
              received.append(data, size);
              if (!sent && received.find("200") != std::string::npos) {
                sent = true;
                client.SendDatagram("ping", 4);
              }
            }),
        net::QuicClient::DoneCallback(
            [&](int error, const std::string& message) {
              std::printf("[masque] error=%d message=%s\n", error,
                          message.c_str());
              done = true;
            }));
    if (id == 0) {
      std::fprintf(stderr, "start failed\n");
      uv_run(&loop, UV_RUN_DEFAULT);
      uv_loop_close(&loop);
      return 1;
    }
    uv_timer_t timer;
    uv_timer_init(&loop, &timer);
    timer.data = &done;
    uv_timer_start(
        &timer,
        [](uv_timer_t* handle) {
          *static_cast<bool*>(handle->data) = true;
        },
        5000, 0);
    while (!done) {
      uv_run(&loop, UV_RUN_ONCE);
    }
    if (!received.empty()) {
      std::printf("[masque] response=%.*s\n",
                  static_cast<int>(received.size()), received.data());
    }
    (void)id;
  }
  uv_run(&loop, UV_RUN_DEFAULT);
  uv_loop_close(&loop);
  return 0;
}
