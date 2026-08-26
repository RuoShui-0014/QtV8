#include "interface/request_callback.h"

#include "interface/request.h"
#include "v8-object.h"

namespace qtv8 {

RequestCallback::RequestCallback(v8::Local<v8::Object> callback)
    : embd::CallbackFunctionBase{callback} {}

RequestCallback::~RequestCallback() {}

// void RequestCallback::SetThis(Request* request) {
//   request_ = request;
// }

// void RequestCallback::RunCall(embd::ScriptState* script_state,
//                               std::vector<v8::Local<v8::Value>>& args) {
//   Call(request_->ToV8(script_state->GetIsolate()), args);
// }

// void RequestCallback::Trace(cppgc::Visitor* visitor) const {
//   visitor->Trace(request_);
//   embd::CallbackFunctionBase::Trace(visitor);
// }

}  // namespace qtv8
