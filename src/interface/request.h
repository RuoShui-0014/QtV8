#pragma once

#include <memory>

#include "base/ref_counter.h"
#include "embedder/emb_string.h"
#include "embedder/script_wrappable.h"
#include "embedder/wrapper_type_info.h"
#include "interface/request_callback.h"
#include "network/http_client_async.h"
#include "run_loop/task_runner.h"

namespace qtv8 {

class Request final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Request(embd::ScriptState* script_state);
  ~Request() override;

  static Request* Create(embd::ScriptState* script_state);

  void Open(const embd::String& method,
            const embd::String& url,
            bool async = true,
            const embd::String& user = {},
            const embd::String& password = {});

  void Send(embd::ScriptState* script_state, const embd::String& data = {});

  void Abort();

  RequestCallback* GetOnabort() { return on_abort_; }
  void SetOnabort(RequestCallback* callback) {
    on_abort_ = callback;
    // on_abort_->SetThis(this);
  }

  RequestCallback* GetOnerror() { return on_error_; }
  void SetOnerror(RequestCallback* callback) {
    on_error_ = callback;
    // on_error_->SetThis(this);
  }

  RequestCallback* GetOnload() { return on_load_; }
  void SetOnload(RequestCallback* callback) {
    on_load_ = callback;
    // on_load_->SetThis(this);
  }

  RequestCallback* GetOnloadend() { return on_load_end_; }
  void SetOnloadend(RequestCallback* callback) {
    on_load_end_ = callback;
    // on_load_end_->SetThis(this);
  }

  RequestCallback* GetOnloadstart() { return on_load_start_; }
  void SetOnloadstart(RequestCallback* callback) {
    on_load_start_ = callback;
    // on_load_start_->SetThis(this);
  }

  RequestCallback* GetOnprogress() { return on_progress_; }
  void SetOnprogress(RequestCallback* callback) {
    on_progress_ = callback;
    // on_progress_->SetThis(this);
  }

  RequestCallback* GetOntimeout() { return on_timeout_; }
  void SetOntimeout(RequestCallback* callback) {
    on_timeout_ = callback;
    // on_timeout_->SetThis(this);
  }

  void Trace(cppgc::Visitor* visitor) const override;

 private:
  std::unique_ptr<net::AsyncHttpClient> client_;
  embd::String method_;
  embd::String url_;
  bool async_;
  embd::String user_;
  embd::String password_;
  net::AsyncHttpClient::RequestId request_id_{};
  cppgc::Member<RequestCallback> on_abort_;
  cppgc::Member<RequestCallback> on_error_;
  cppgc::Member<RequestCallback> on_load_;
  cppgc::Member<RequestCallback> on_load_end_;
  cppgc::Member<RequestCallback> on_load_start_;
  cppgc::Member<RequestCallback> on_progress_;
  cppgc::Member<RequestCallback> on_timeout_;
};

}  // namespace qtv8
