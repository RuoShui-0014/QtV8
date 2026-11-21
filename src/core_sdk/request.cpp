#include "core_sdk/request.h"

#include <simdutf.h>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "network/http.h"
#include "network/network_service.h"
#include "run_loop/task_runner.h"
#include "v8-primitive.h"
#include "v8_embedded/persistent.h"
#include "v8_embedded/to_v8_traits.h"
#include "v8_embedded/v8_binding.h"
#include "v8_embedded/v8_per_isolate_data.h"

#include "v8_http_response.h"

namespace qtv8 {

namespace {

// XHR 规定已知方法名大小写不敏感并统一成大写；自定义方法（WebDAV 等）保持原样。
std::string NormalizeMethod(const embd::String& method) {
  std::string value{method.GetString()};
  std::string upper{value};
  std::transform(upper.begin(), upper.end(), upper.begin(), [](unsigned char ch) {
    return static_cast<char>(std::toupper(ch));
  });
  static constexpr std::string_view kKnownMethods[]{
      "DELETE", "GET", "HEAD", "OPTIONS", "POST", "PUT"};
  for (std::string_view known : kKnownMethods) {
    if (upper == known) {
      return upper;
    }
  }
  return value;
}

std::string EncodeBase64(std::string_view input) {
  if (input.empty()) {
    return {};
  }
  std::string encoded(
      simdutf::base64_length_from_binary(input.size(), simdutf::base64_default),
      '\0');
  const size_t written{simdutf::binary_to_base64(
      input.data(), input.size(), encoded.data(), simdutf::base64_default)};
  encoded.resize(written);
  return encoded;
}

}  // namespace

Request::Request(embd::ScriptState* script_state) {
  SPDLOG_TRACE("Request::Request");
  callback_state_ = std::make_shared<CallbackState>();
  callback_state_->request = this;
}

Request::~Request() {
  SPDLOG_TRACE("Request::~Request");
  if (callback_state_) {
    std::lock_guard lock{callback_state_->mutex};
    callback_state_->request = nullptr;
  }
  if (request_id_ != 0) {
    net::SharedNetworkService().Cancel(request_id_);
  }
}

Request* Request::Create(embd::ScriptState* script_state) {
  return embd::MakeThreadCppgcObject<Request>(script_state);
}

// ---------------------------------------------------------------------------
// XHR API
// ---------------------------------------------------------------------------
void Request::Open(const embd::String& method,
                   const embd::String& url,
                   bool async,
                   const embd::String& user,
                   const embd::String& password) {
  if (request_id_ != 0) {
    net::SharedNetworkService().Cancel(request_id_);
    request_id_ = 0;
  }
  // 让旧请求的迟到回调失效。
  ++generation_;

  method_ = method;
  url_ = url;
  async_ = async;
  user_ = user;
  password_ = password;

  request_headers_.clear();
  status_ = 0;
  status_text_ = embd::String{};
  response_text_ = embd::String{};
  response_url_ = embd::String{};
  response_headers_.clear();

  opened_ = true;
  sent_ = false;
  ChangeReadyState(ReadyState::kOpened);
}

void Request::SetRequestHeader(const embd::String& name,
                               const embd::String& value) {
  if (!opened_ || sent_) {
    SPDLOG_WARN("Request::setRequestHeader ignored: invalid state {}",
                GetReadyState());
    return;
  }
  if (name.empty()) {
    return;
  }
  request_headers_.emplace_back(name.GetString(), value.GetString());
}

void Request::BuildRequest(net::HttpRequest& request,
                           const embd::String& body) const {
  // method_string 优先于枚举，XHR 允许任意合法的 method token。
  request.method_string = NormalizeMethod(method_);
  request.url = url_.GetString();
  request.body = body.GetString();
  request.timeout_ms = static_cast<int32_t>(timeout_ms_);

  for (const auto& [name, value] : request_headers_) {
    request.headers.Add(name, value);
  }

  // XHR open(method, url, async, user, password) 的凭据 -> Basic 认证。
  if (!user_.empty()) {
    const std::string credentials{
        user_.GetString() + ":" + password_.GetString()};
    request.headers.Add("Authorization", "Basic " + EncodeBase64(credentials));
  }
}

void Request::Send(embd::ScriptState* script_state, const embd::String& body) {
  if (!opened_ || sent_) {
    SPDLOG_WARN("Request::send ignored: invalid state {}",
                GetReadyState());
    return;
  }
  sent_ = true;

  const uint64_t generation{generation_};
  std::shared_ptr<CallbackState> callback_state{callback_state_};
  auto task_runner{embd::V8PerIsolateData::From(script_state->GetIsolate())
                       ->GetUVTaskRunner()};

  // 把网络线程回调安全地投递到 isolate 线程。闭包只持有普通堆对象，不持有
  // 任何 cppgc 句柄：即使网络请求比 isolate 活得更久，析构这些闭包也是安全的。
  // 真正执行时先在 isolate 线程建立强引用，避免处理过程中 Request 被 GC 回收。
  auto post_to_isolate = [callback_state, task_runner,
                          generation](auto handler) {
    task_runner->PostTask(
        [callback_state, generation, handler = std::move(handler)]() mutable {
          Request* self{nullptr};
          {
            std::lock_guard lock{callback_state->mutex};
            self = callback_state->request;
          }
          if (self == nullptr || self->generation_ != generation) {
            return;
          }
          embd::Persistent<Request> keep_alive(self);
          handler(*self);
        },
        uv::TaskRunner::kNormal);
  };

  net::HttpRequest request;
  BuildRequest(request, body);

  // XHR 在 send() 时同步触发 loadstart。
  FireEvent(GetOnloadstart(), {});

  if (!async_) {
    SendSync(std::move(request));
    return;
  }

  request.onloadstart = [post_to_isolate](const net::ResponseStartInfo& info) {
    post_to_isolate([info](Request& self) { self.HandleResponseStart(info); });
  };
  request.onprogress = [post_to_isolate](const char* data, size_t size) {
    std::string chunk{data, size};
    post_to_isolate([chunk = std::move(chunk)](Request& self) mutable {
      self.HandleProgress(std::move(chunk));
    });
  };
  request.onload = [post_to_isolate](const net::HttpResponse& response) {
    net::HttpResponse copy{response};
    post_to_isolate([response = std::move(copy)](Request& self) {
      self.HandleLoad(response);
    });
  };
  request.onerror = [post_to_isolate](const std::string& error) {
    post_to_isolate([error](Request& self) { self.HandleError(error); });
  };
  request.ontimeout = [post_to_isolate]() {
    post_to_isolate([](Request& self) { self.HandleTimeout(); });
  };
  request.onabort = [post_to_isolate]() {
    post_to_isolate([](Request& self) { self.HandleAbort(); });
  };
  // 不接管 onloadend：终止事件处理完后再统一触发，保证顺序为
  // onload/onerror/ontimeout/onabort -> onloadend。

  const uint64_t id{net::SharedNetworkService().Send(std::move(request))};
  request_id_ = id;
  if (id == 0) {
    HandleError("Failed to send request: network service is not running.");
  }
}

void Request::SendSync(net::HttpRequest request) {
  struct SyncState {
    std::mutex mutex;
    std::condition_variable cv;
    bool done{false};
    enum class Kind { kLoad, kError, kTimeout, kAbort } kind{Kind::kError};
    net::HttpResponse response;
    std::string error;
    net::ResponseStartInfo start_info;
    bool has_start_info{false};
  };

  auto state{std::make_shared<SyncState>()};
  request.onloadstart = [state](const net::ResponseStartInfo& info) {
    std::lock_guard lock{state->mutex};
    state->start_info = info;
    state->has_start_info = true;
  };
  request.onload = [state](const net::HttpResponse& response) {
    std::lock_guard lock{state->mutex};
    state->response = response;
    state->kind = SyncState::Kind::kLoad;
    state->done = true;
    state->cv.notify_all();
  };
  request.onerror = [state](const std::string& error) {
    std::lock_guard lock{state->mutex};
    state->error = error;
    state->kind = SyncState::Kind::kError;
    state->done = true;
    state->cv.notify_all();
  };
  request.ontimeout = [state]() {
    std::lock_guard lock{state->mutex};
    state->kind = SyncState::Kind::kTimeout;
    state->done = true;
    state->cv.notify_all();
  };
  request.onabort = [state]() {
    std::lock_guard lock{state->mutex};
    state->kind = SyncState::Kind::kAbort;
    state->done = true;
    state->cv.notify_all();
  };

  const uint64_t id{net::SharedNetworkService().Send(std::move(request))};
  request_id_ = id;
  if (id == 0) {
    HandleError("Failed to send request: network service is not running.");
    return;
  }

  {
    std::unique_lock lock{state->mutex};
    state->cv.wait(lock, [&state]() { return state->done; });
  }
  request_id_ = 0;

  // 回到 isolate 线程，按 XHR 的顺序补发事件。
  if (state->has_start_info) {
    HandleResponseStart(state->start_info);
  }
  switch (state->kind) {
    case SyncState::Kind::kLoad:
      HandleLoad(state->response);
      break;
    case SyncState::Kind::kError:
      HandleError(std::move(state->error));
      break;
    case SyncState::Kind::kTimeout:
      HandleTimeout();
      break;
    case SyncState::Kind::kAbort:
      HandleAbort();
      break;
  }
}

void Request::Abort() {
  // XHR: 只有存在在途请求时才需要中止；其它状态（UNSENT/OPENED 未 send/DONE）
  // 调用 abort() 都是 no-op。
  if (request_id_ != 0) {
    net::SharedNetworkService().Cancel(request_id_);
  }
}

embd::String Request::GetResponseHeader(const embd::String& name) const {
  const std::string target{name.GetString()};
  std::string result;
  for (const auto& [key, value] : response_headers_) {
    if (key.size() != target.size()) {
      continue;
    }
    const bool equal{std::equal(
        key.begin(), key.end(), target.begin(), [](unsigned char lhs,
                                                   unsigned char rhs) {
          return std::tolower(lhs) == std::tolower(rhs);
        })};
    if (!equal) {
      continue;
    }
    if (!result.empty()) {
      result.append(", ");
    }
    result.append(value);
  }
  return embd::String{std::move(result)};
}

embd::String Request::GetAllResponseHeaders() const {
  std::string result;
  for (const auto& [key, value] : response_headers_) {
    result.append(key).append(": ").append(value).append("\r\n");
  }
  return embd::String{std::move(result)};
}

// ---------------------------------------------------------------------------
// 事件派发（全部在 isolate 线程）
// ---------------------------------------------------------------------------
void Request::FireEvent(RequestCallback* callback,
                        std::vector<v8::Local<v8::Value>> args) {
  if (callback == nullptr) {
    return;
  }
  embd::ScriptState* script_state{callback->IncumbentScriptState()};
  if (script_state == nullptr) {
    return;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::HandleScope handle_scope{isolate};
  callback->Call(ToV8(isolate), args);
}

void Request::ChangeReadyState(ReadyState state) {
  if (ready_state_ == state) {
    return;
  }
  ready_state_ = state;
  FireEvent(GetOnreadystatechange(), {});
}

void Request::DispatchLoadEnd() {
  FireEvent(GetOnloadend(), {});
}

void Request::HandleResponseStart(const net::ResponseStartInfo& info) {
  if (ready_state_ == ReadyState::kDone) {
    return;
  }
  status_ = info.status_code;
  status_text_ = info.status_text;
  response_url_ = info.url;
  response_headers_ = info.headers;
  ChangeReadyState(ReadyState::kHeadersReceived);
}

void Request::HandleProgress(std::string chunk) {
  if (ready_state_ == ReadyState::kDone) {
    return;
  }
  response_text_ += chunk;
  if (ready_state_ == ReadyState::kHeadersReceived) {
    ChangeReadyState(ReadyState::kLoading);
  }

  RequestCallback* callback{GetOnprogress()};
  if (callback == nullptr) {
    return;
  }
  embd::ScriptState* script_state{callback->IncumbentScriptState()};
  if (script_state == nullptr) {
    return;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::HandleScope handle_scope{isolate};
  std::vector<v8::Local<v8::Value>> args{
      v8::String::NewFromUtf8(isolate, chunk.data(), v8::NewStringType::kNormal,
                              static_cast<int>(chunk.size()))
          .ToLocalChecked(),
      v8::Uint32::NewFromUnsigned(isolate,
                                  static_cast<uint32_t>(chunk.size()))};
  callback->Call(ToV8(isolate), args);
}

void Request::HandleLoad(const net::HttpResponse& response) {
  if (ready_state_ == ReadyState::kDone) {
    return;
  }
  status_ = response.status_code;
  if (!response.status_text.empty()) {
    status_text_ = response.status_text;
  }
  if (!response.effective_url.empty()) {
    response_url_ = response.effective_url;
  }
  response_headers_ = response.headers.All();
  response_text_ = response.body;

  request_id_ = 0;
  sent_ = false;
  ChangeReadyState(ReadyState::kDone);

  if (RequestCallback* callback{GetOnload()}; callback != nullptr) {
    if (embd::ScriptState* script_state{callback->IncumbentScriptState()};
        script_state != nullptr) {
      V8HttpResponse* dictionary{embd::MakeThreadCppgcObject<V8HttpResponse>()};
      dictionary->status_code = response.status_code;
      dictionary->body = response.body;
      dictionary->status_text = response.status_text;
      dictionary->success = response.success;
      dictionary->error_message = response.error_message;
      dictionary->effective_url = response.effective_url;

      v8::Isolate* isolate{script_state->GetIsolate()};
      v8::HandleScope handle_scope{isolate};
      std::vector<v8::Local<v8::Value>> args{
          embd::ToV8Traits<V8HttpResponse>::ToV8(script_state, dictionary)};
      callback->Call(ToV8(isolate), args);
    }
  }

  DispatchLoadEnd();
}

void Request::HandleError(std::string error) {
  if (ready_state_ == ReadyState::kDone) {
    return;
  }
  status_ = 0;
  request_id_ = 0;
  sent_ = false;
  ChangeReadyState(ReadyState::kDone);

  if (RequestCallback* callback{GetOnerror()}; callback != nullptr) {
    if (embd::ScriptState* script_state{callback->IncumbentScriptState()};
        script_state != nullptr) {
      v8::Isolate* isolate{script_state->GetIsolate()};
      v8::HandleScope handle_scope{isolate};
      std::vector<v8::Local<v8::Value>> args{
          embd::V8String(isolate, error.c_str())};
      callback->Call(ToV8(isolate), args);
    }
  }

  DispatchLoadEnd();
}

void Request::HandleTimeout() {
  if (ready_state_ == ReadyState::kDone) {
    return;
  }
  status_ = 0;
  request_id_ = 0;
  sent_ = false;
  ChangeReadyState(ReadyState::kDone);
  FireEvent(GetOntimeout(), {});
  DispatchLoadEnd();
}

void Request::HandleAbort() {
  if (ready_state_ == ReadyState::kDone) {
    return;
  }
  status_ = 0;
  request_id_ = 0;
  sent_ = false;
  ChangeReadyState(ReadyState::kDone);
  FireEvent(GetOnabort(), {});
  // abort 后回到 UNSENT；在 loadend 之前设置，保证 loadend 里观察到的是 0。
  ready_state_ = ReadyState::kUnsent;
  DispatchLoadEnd();
}

void Request::Trace(cppgc::Visitor* visitor) const {
  visitor->Trace(on_readystatechange_);
  visitor->Trace(on_abort_);
  visitor->Trace(on_error_);
  visitor->Trace(on_load_);
  visitor->Trace(on_load_end_);
  visitor->Trace(on_load_start_);
  visitor->Trace(on_progress_);
  visitor->Trace(on_timeout_);
  embd::ScriptWrappable::Trace(visitor);
}

}  // namespace qtv8
