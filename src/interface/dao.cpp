#include "interface/dao.h"

#include <simdutf.h>

#include "interface/timer_callback.h"
#include "spdlog/spdlog.h"
#include "v8_embedded/persistent.h"
#include "v8_embedded/v8_per_isolate_data.h"


namespace qtv8 {

Dao::Dao() {
  SPDLOG_TRACE("Dao::Dao");
}

Dao::~Dao() {
  SPDLOG_TRACE("Dao::~Dao");
}

Dao* Dao::Create() {
  return embd::MakeThreadCppgcObject<Dao>();
}

embd::String Dao::Atob(embd::ExceptionState& excpetion_state,
                       const embd::String& input) {
  size_t decoded_size{
      simdutf::maximal_binary_length_from_base64(input.data(), input.size())};
  std::string output(decoded_size, '\0');
  simdutf::result result{simdutf::base64_to_binary(
      input.data(), input.size(), output.data(), simdutf::base64_default)};
  if (result.error != simdutf::error_code::SUCCESS) {
    excpetion_state.ThrowTypeError(
        "Failed to execute 'atob' on 'Window': The string to be decoded is not "
        "correctly encoded.");
    return {};
  }

  output.resize(result.count);
  return output;
}

embd::String Dao::Btoa(embd::ExceptionState& excpetion_state,
                       const embd::String& input) {
  size_t encoded_size{simdutf::base64_length_from_binary(
      input.size(), simdutf::base64_default)};
  std::string output(encoded_size, '\0');
  size_t result{
      simdutf::binary_to_base64(input.data(), input.size(), output.data())};
  if (result != encoded_size) {
    excpetion_state.ThrowTypeError("Failed to encode.");
    return {};
  }
  return output;
}

int64_t Dao::SetTimeout(embd::ScriptState* script_state,
                        TimerCallback* handler,
                        uint64_t timeout,
                        const std::vector<embd::ScriptValue>& args) {
  handler->SetArgs(args);
  auto* v8_per_isolate_data{
      embd::V8PerIsolateData::From(script_state->GetIsolate())};
  return v8_per_isolate_data->GetUVTaskRunner()->PostTimeoutTask(
      [callback{embd::WrapPersistent(handler)}]() { callback->RunCall(); },
      timeout);
}

void Dao::ClearTimeout(embd::ScriptState* script_state, int64_t id) {
  if (id >= 0) {
    auto* v8_per_isolate_data{
        embd::V8PerIsolateData::From(script_state->GetIsolate())};
    v8_per_isolate_data->GetUVTaskRunner()->CancelTimer(id);
  }
}

int64_t Dao::SetInterval(embd::ScriptState* script_state,
                         TimerCallback* handler,
                         uint64_t interval,
                         const std::vector<embd::ScriptValue>& args) {
  handler->SetArgs(args);
  auto* v8_per_isolate_data{
      embd::V8PerIsolateData::From(script_state->GetIsolate())};
  return v8_per_isolate_data->GetUVTaskRunner()->PostIntervalTask(
      [callback{embd::WrapPersistent(handler)}]() { callback->RunCall(); },
      interval);
}

void Dao::ClearInterval(embd::ScriptState* script_state, int64_t id) {
  if (id >= 0) {
    auto* v8_per_isolate_data{
        embd::V8PerIsolateData::From(script_state->GetIsolate())};
    v8_per_isolate_data->GetUVTaskRunner()->CancelTimer(id);
  }
}

void Dao::Trace(cppgc::Visitor* visitor) const {
  SPDLOG_TRACE("Dao::Trace");
  embd::ScriptWrappable::Trace(visitor);
}

}  // namespace qtv8
