#pragma once

#include "cppgc/member.h"
#include "v8_embedded/callback_function_base.h"

namespace qtv8 {

class Request;

class RequestCallback : public embd::CallbackFunctionBase {
 public:
  RequestCallback(v8::Local<v8::Object> callback);
  ~RequestCallback();

  //   void SetThis(Request* request);

  //   void RunCall(embd::ScriptState* script_state,
  //                std::vector<v8::Local<v8::Value>>& args);

  //   void Trace(cppgc::Visitor* visitor) const override;

 private:
  //   cppgc::Member<Request> request_;
};

}  // namespace qtv8
