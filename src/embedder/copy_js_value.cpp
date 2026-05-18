#include "embedder/copy_js_value.h"

namespace embedder {

CopyJsValue::CopyJsValue(v8::Isolate* isolate,
                         const v8::Local<v8::Context> context,
                         const v8::Local<v8::Value> value) {
  v8::HandleScope handle_scope{isolate};
  v8::Context::Scope context_scope{context};

  v8::ValueSerializer serializer{isolate};
  serializer.WriteHeader();
  if (serializer.WriteValue(context, value).FromMaybe(false)) {
    buffer_ = serializer.Release();
  }
}
CopyJsValue::~CopyJsValue() {
  Clear();
}

CopyJsValue::CopyJsValue(CopyJsValue&& copy_data) noexcept
    : buffer_{std::exchange(copy_data.buffer_, {})} {}

CopyJsValue& CopyJsValue::operator=(CopyJsValue&& copy_data) noexcept {
  buffer_ = std::exchange(copy_data.buffer_, {});
  return *this;
}

void CopyJsValue::Serializer(v8::Isolate* isolate,
                             const v8::Local<v8::Context> context,
                             const v8::Local<v8::Value> value) {
  v8::HandleScope handle_scope{isolate};

  v8::ValueSerializer serializer{isolate};
  serializer.WriteHeader();
  if (serializer.WriteValue(context, value).FromMaybe(false)) {
    Clear();
    buffer_ = serializer.Release();
  }
}

v8::Local<v8::Value> CopyJsValue::Deserializer(
    v8::Isolate* isolate,
    const v8::Local<v8::Context> context) const {
  if (IsEmpty()) {
    return {};
  }

  v8::Isolate::Scope isolate_scope{isolate};
  v8::EscapableHandleScope escapable_handle_scope{isolate};
  v8::TryCatch try_catch{isolate};

  v8::ValueDeserializer deserializer{isolate, buffer_.first, buffer_.second};
  deserializer.ReadHeader(context);
  v8::Local<v8::Value> result{};
  if (!deserializer.ReadValue(context).ToLocal(&result)) {
    result = try_catch.Exception();
    try_catch.Reset();
  }
  return escapable_handle_scope.Escape(result);
}

void CopyJsValue::Clear() {
  if (!IsEmpty()) {
    DataDelegate data_delegate;
    data_delegate.FreeBufferMemory(buffer_.first);
    buffer_ = {};
  }
}

std::pair<uint8_t*, size_t> ExternalData::Serializer(
    v8::Isolate* isolate,
    const v8::Local<v8::Context> context,
    const v8::Local<v8::Value> result) {
  v8::Isolate::Scope isolate_scope{isolate};
  v8::HandleScope handle_scope{isolate};

  v8::ValueSerializer serializer{isolate};
  serializer.WriteHeader();
  if (!serializer.WriteValue(context, result).FromMaybe(false)) {
    return {};
  }
  return serializer.Release();
}
v8::Local<v8::Value> ExternalData::Deserializer(
    v8::Isolate* isolate,
    const v8::Local<v8::Context> context,
    const std::pair<uint8_t*, size_t>& buffer) {
  v8::EscapableHandleScope escapable_handle_scope{isolate};
  v8::Context::Scope context_scope{context};
  v8::TryCatch try_catch{isolate};

  v8::ValueDeserializer deserializer{isolate, buffer.first, buffer.second};
  deserializer.ReadHeader(context);
  v8::Local<v8::Value> result{};
  if (!deserializer.ReadValue(context).ToLocal(&result)) {
    result = try_catch.Exception();
    try_catch.Reset();
  }
  FreeBufferMemory(buffer);
  return escapable_handle_scope.Escape(result);
}

void ExternalData::FreeBufferMemory(const std::pair<uint8_t*, size_t>& buffer) {
  DataDelegate data_delegate;
  data_delegate.FreeBufferMemory(buffer.first);
}

}  // namespace embedder
