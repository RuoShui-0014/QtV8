#pragma once

#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

#include "cppgc/member.h"
#include "core_sdk/request_callback.h"
#include "v8_embedded/embd_string.h"
#include "v8_embedded/script_wrappable.h"
#include "v8_embedded/wrapper_type_info.h"

namespace net {
struct HttpRequest;
struct HttpResponse;
struct ResponseStartInfo;
}  // namespace net

namespace qtv8 {

// 基于 net::NetworkService（libuv + BoringSSL）的 XMLHttpRequest 风格实现。
//
// 线程模型：NetworkService 的回调在它自己的服务线程触发，这里统一把数据
// 拷贝/移动到 V8 isolate 线程（uv::TaskRunner）后再更新状态、调用 JS 回调，
// 因此 JS 始终只在 isolate 线程被调用。
class Request final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  // XMLHttpRequest.readyState
  enum class ReadyState : uint16_t {
    kUnsent = 0,
    kOpened = 1,
    kHeadersReceived = 2,
    kLoading = 3,
    kDone = 4,
  };

  explicit Request(embd::ScriptState* script_state);
  ~Request() override;

  static Request* Create(embd::ScriptState* script_state);

  // --- XHR API -------------------------------------------------------------
  void Open(const embd::String& method,
            const embd::String& url,
            bool async = true,
            const embd::String& user = {},
            const embd::String& password = {});

  void SetRequestHeader(const embd::String& name, const embd::String& value);

  void Send(embd::ScriptState* script_state, const embd::String& body = {});

  void Abort();

  [[nodiscard]] embd::String GetResponseHeader(const embd::String& name) const;
  [[nodiscard]] embd::String GetAllResponseHeaders() const;

  // --- XHR 状态 ------------------------------------------------------------
  [[nodiscard]] uint16_t GetReadyState() const {
    return static_cast<uint16_t>(ready_state_);
  }
  [[nodiscard]] int32_t GetStatus() const { return status_; }
  [[nodiscard]] const embd::String& GetStatusText() const {
    return status_text_;
  }
  [[nodiscard]] const embd::String& GetResponseText() const {
    return response_text_;
  }
  [[nodiscard]] const embd::String& GetResponseURL() const {
    return response_url_;
  }
  [[nodiscard]] uint32_t GetTimeout() const { return timeout_ms_; }
  void SetTimeout(uint32_t timeout_ms) { timeout_ms_ = timeout_ms; }

  // --- 事件回调 ------------------------------------------------------------
  RequestCallback* GetOnreadystatechange() { return on_readystatechange_; }
  void SetOnreadystatechange(RequestCallback* callback) {
    on_readystatechange_ = callback;
  }

  RequestCallback* GetOnabort() { return on_abort_; }
  void SetOnabort(RequestCallback* callback) { on_abort_ = callback; }

  RequestCallback* GetOnerror() { return on_error_; }
  void SetOnerror(RequestCallback* callback) { on_error_ = callback; }

  RequestCallback* GetOnload() { return on_load_; }
  void SetOnload(RequestCallback* callback) { on_load_ = callback; }

  RequestCallback* GetOnloadend() { return on_load_end_; }
  void SetOnloadend(RequestCallback* callback) { on_load_end_ = callback; }

  RequestCallback* GetOnloadstart() { return on_load_start_; }
  void SetOnloadstart(RequestCallback* callback) { on_load_start_ = callback; }

  RequestCallback* GetOnprogress() { return on_progress_; }
  void SetOnprogress(RequestCallback* callback) { on_progress_ = callback; }

  RequestCallback* GetOntimeout() { return on_timeout_; }
  void SetOntimeout(RequestCallback* callback) { on_timeout_ = callback; }

  void Trace(cppgc::Visitor* visitor) const override;

 private:
  // 构造 net::HttpRequest（method/url/headers/body/timeout/credentials）。
  void BuildRequest(net::HttpRequest& request, const embd::String& body) const;

  // 同步 send()（open 的 async=false）：阻塞 isolate 线程直到请求结束。
  void SendSync(net::HttpRequest request);

  // 以下都在 isolate 线程执行。
  void FireEvent(RequestCallback* callback,
                 std::vector<v8::Local<v8::Value>> args);
  void ChangeReadyState(ReadyState state);
  void HandleResponseStart(const net::ResponseStartInfo& info);
  void HandleProgress(std::string chunk);
  void HandleLoad(const net::HttpResponse& response);
  void HandleError(std::string error);
  void HandleTimeout();
  void HandleAbort();
  void DispatchLoadEnd();

  // --- 请求配置 ------------------------------------------------------------
  embd::String method_;
  embd::String url_;
  embd::String user_;
  embd::String password_;
  bool async_{true};
  bool opened_{false};
  bool sent_{false};
  uint32_t timeout_ms_{30000};
  std::vector<std::pair<std::string, std::string>> request_headers_;

  // --- XHR 状态 ------------------------------------------------------------
  ReadyState ready_state_{ReadyState::kUnsent};
  int32_t status_{0};
  embd::String status_text_;
  embd::String response_text_;
  embd::String response_url_;
  std::vector<std::pair<std::string, std::string>> response_headers_;

  // 在途请求 id（net::NetworkService::RequestId）。
  uint64_t request_id_{0};

  // open()/send() 的代次：重新 open() 后丢弃旧请求的迟到回调。
  uint64_t generation_{0};

  // 异步回调的生命周期令牌。
  //
  // NetworkService 的回调保存在网络层的请求对象里，可能比 isolate（甚至比
  // Request 本身）活得更久。这些回调里绝不能持有 cppgc 句柄（WeakPersistent
  // 等），否则 isolate 销毁后析构它们会访问已释放的 cppgc heap。这里只持有一个
  // 普通堆对象：Request 析构时把 request 置空，回调任务据此放弃执行。
  struct CallbackState {
    std::mutex mutex;
    Request* request{nullptr};
  };
  std::shared_ptr<CallbackState> callback_state_;

  cppgc::Member<RequestCallback> on_readystatechange_;
  cppgc::Member<RequestCallback> on_abort_;
  cppgc::Member<RequestCallback> on_error_;
  cppgc::Member<RequestCallback> on_load_;
  cppgc::Member<RequestCallback> on_load_end_;
  cppgc::Member<RequestCallback> on_load_start_;
  cppgc::Member<RequestCallback> on_progress_;
  cppgc::Member<RequestCallback> on_timeout_;
};

}  // namespace qtv8
