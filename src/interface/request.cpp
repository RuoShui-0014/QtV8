#include "interface/request.h"

#include <spdlog/spdlog.h>

#include <vector>

#include "run_loop/task_runner.h"
#include "v8-primitive.h"
#include "v8_embedded/persistent.h"
#include "v8_embedded/script_wrappable.h"
#include "v8_embedded/to_v8_traits.h"
#include "v8_embedded/v8_binding.h"
#include "v8_embedded/v8_per_isolate_data.h"
#include "v8_http_response.h"

namespace qtv8 {

Request::Request(embd::ScriptState* script_state) {
  SPDLOG_TRACE("Request::Request");
}

Request::~Request() {
  SPDLOG_TRACE("Request::~Request");
  if (client_ && request_id_) {
    client_->Cancel(request_id_);
  }
}

Request* Request::Create(embd::ScriptState* script_state) {
  return embd::MakeThreadCppgcObject<Request>(script_state);
}

void Request::Open(const embd::String& method,
                   const embd::String& url,
                   bool async,
                   const embd::String& user,
                   const embd::String& password) {
  method_ = std::move(method);
  url_ = std::move(url);
  async_ = async;
  user_ = std::move(user);
  password_ = std::move(password);
}

void Request::Send(embd::ScriptState* script_state, const embd::String& data) {
  auto weak_this{embd::WrapWeakPersistent(this)};
  auto* per_isolate_data{
      embd::V8PerIsolateData::From(script_state->GetIsolate())};
  auto task_runner{per_isolate_data->GetUVTaskRunner()};
  client_ = std::make_unique<net::AsyncHttpClient>(task_runner->GetHandle());
  net::HttpRequest request{
      .method = net::StringToHttpMethod(method_.GetString()),
      .url = url_.GetString(),
      .timeout_ms = 30000,
      .onloadstart =
          [weak_this, task_runner]() {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this] {
                  if (!weak_this) {
                    return;
                  }
                  auto* callback{weak_this->GetOnloadstart()};
                  if (!callback) {
                    return;
                  }
                  auto* script_state{callback->IncumbentScriptState()};
                  std::vector<v8::Local<v8::Value>> args;
                  callback->Call(weak_this->ToV8(script_state->GetIsolate()),
                                 args);
                },
                uv::TaskRunner::kNormal);
          },
      .onprogress =
          [weak_this, task_runner](const char* data, size_t size) {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this, data{std::string{""}}, size] {
                  if (!weak_this) {
                    return;
                  }
                  auto* callback{weak_this->GetOnprogress()};
                  if (!callback) {
                    return;
                  }
                  auto* script_state{callback->IncumbentScriptState()};
                  v8::Isolate* isolate{script_state->GetIsolate()};
                  std::vector<v8::Local<v8::Value>> args{
                      embd::V8String(isolate, data),
                      v8::Uint32::New(isolate, size)};
                  callback->Call(weak_this->ToV8(isolate), args);
                },
                uv::TaskRunner::kNormal);
          },
      .onload =
          [weak_this, task_runner](const net::HttpResponse& response) {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this, response{std::move(response)}] {
                  if (!weak_this) {
                    return;
                  }
                  auto* callback{weak_this->GetOnload()};
                  if (!callback) {
                    return;
                  }
                  V8HttpResponse* resp{
                      embd::MakeThreadCppgcObject<V8HttpResponse>()};
                  resp->status_code = response.status_code;
                  resp->body = response.body;
                  resp->status_text = response.status_text;
                  resp->success = response.success;
                  resp->error_message = response.error_message;
                  resp->effective_url = response.effective_url;
                  auto* script_state{callback->IncumbentScriptState()};
                  std::vector<v8::Local<v8::Value>> args{
                      embd::ToV8Traits<V8HttpResponse>::ToV8(script_state,
                                                             resp)};
                  callback->Call(weak_this->ToV8(script_state), args);
                },
                uv::TaskRunner::kNormal);
          },
      .onerror =
          [weak_this, task_runner](const std::string& err) {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this, error = std::move(err)] {
                  if (!weak_this) {
                    return;
                  }
                  auto* callback{weak_this->GetOnerror()};
                  if (!callback) {
                    return;
                  }
                  auto* script_state{callback->IncumbentScriptState()};
                  v8::Isolate* isolate{script_state->GetIsolate()};
                  std::vector<v8::Local<v8::Value>> args{
                      embd::V8String(isolate, error)};
                  callback->Call(weak_this->ToV8(isolate), args);
                },
                uv::TaskRunner::kNormal);
          },
      .ontimeout =
          [weak_this, task_runner]() {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this] {
                  if (!weak_this) {
                    return;
                  }
                  auto* callback{weak_this->GetOntimeout()};
                  if (!callback) {
                    return;
                  }
                  auto* script_state{callback->IncumbentScriptState()};
                  std::vector<v8::Local<v8::Value>> args;
                  callback->Call(weak_this->ToV8(script_state->GetIsolate()),
                                 args);
                },
                uv::TaskRunner::kNormal);
          },
      .onabort =
          [weak_this, task_runner]() {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this] {
                  if (!weak_this) {
                    return;
                  }
                  auto* callback{weak_this->GetOnabort()};
                  if (!callback) {
                    return;
                  }
                  auto* script_state{callback->IncumbentScriptState()};
                  std::vector<v8::Local<v8::Value>> args;
                  callback->Call(weak_this->ToV8(script_state->GetIsolate()),
                                 args);
                },
                uv::TaskRunner::kNormal);
          },
      .onloadend =
          [weak_this, task_runner]() {
            if (!weak_this) {
              return;
            }
            task_runner->PostTask(
                [weak_this] {
                  if (!weak_this) {
                    return;
                  }
                  weak_this->Abort();

                  auto* callback{weak_this->GetOnloadend()};
                  if (!callback) {
                    return;
                  }
                  auto* script_state{callback->IncumbentScriptState()};
                  v8::Isolate* isolate{script_state->GetIsolate()};
                  std::vector<v8::Local<v8::Value>> args;
                  callback->Call(weak_this->ToV8(isolate), args);
                },
                uv::TaskRunner::kNormal);
          }};
  request_id_ = client_->Send(std::move(request));
}

void Request::Abort() {
  if (client_) {
    client_->Cancel(request_id_);
    client_.reset();
    request_id_ = 0;
  }
}

void Request::Trace(cppgc::Visitor* visitor) const {
  SPDLOG_TRACE("Request::Trace");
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
