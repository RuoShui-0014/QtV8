#pragma once

#include <v8.h>

namespace embedder {

class DataDelegate final : public v8::ValueSerializer::Delegate {
 public:
  DataDelegate() = default;
  ~DataDelegate() override = default;

  void ThrowDataCloneError(v8::Local<v8::String> msg) override {}
};

class CopyJsValue {
  std::pair<uint8_t*, size_t> buffer_;

 public:
  CopyJsValue() = default;
  CopyJsValue(v8::Isolate* isolate,
              v8::Local<v8::Context> context,
              v8::Local<v8::Value> value);
  ~CopyJsValue();

  CopyJsValue(CopyJsValue&&) noexcept;
  CopyJsValue& operator=(CopyJsValue&&) noexcept;

  CopyJsValue(const CopyJsValue&) = delete;
  CopyJsValue& operator=(const CopyJsValue&) = delete;

  void Serializer(v8::Isolate* isolate,
                  const v8::Local<v8::Context> context,
                  const v8::Local<v8::Value> value);
  v8::Local<v8::Value> Deserializer(v8::Isolate* isolate,
                                    const v8::Local<v8::Context> context) const;
  bool IsEmpty() const { return buffer_.first == nullptr; }

 private:
  size_t GetSize() const { return buffer_.second; }
  void Clear();
};

class ExternalData {
 public:
  struct SourceData {
    v8::Isolate* isolate;
    v8::Local<v8::Context> context;
    v8::Local<v8::Value> result;
  };
  struct TargetData {
    v8::Isolate* isolate;
    v8::Local<v8::Context> context;
    v8::Local<v8::Value>* result;
  };

  static std::pair<uint8_t*, size_t> Serializer(
      v8::Isolate* isolate,
      const v8::Local<v8::Context> context,
      const v8::Local<v8::Value> result);
  static v8::Local<v8::Value> Deserializer(
      v8::Isolate* isolate,
      const v8::Local<v8::Context> context,
      const std::pair<uint8_t*, size_t>& buffer);
  static void FreeBufferMemory(const std::pair<uint8_t*, size_t>& buffer);
};

}  // namespace embedder
