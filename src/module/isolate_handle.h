#pragma once

#include <v8.h>

namespace embedder {
class V8PerIsolateData;
}

namespace qtv8 {

class V8Runner;
class ContextHandle;

class IsolateHandle : public std::enable_shared_from_this<IsolateHandle> {
 public:
  class Scope {
   public:
    explicit Scope(v8::Isolate* isolate)
        : isolate_scope_{isolate}, handle_scope_{isolate} {}
    ~Scope() = default;

   private:
    v8::Isolate::Scope isolate_scope_;
    v8::HandleScope handle_scope_;
  };

  explicit IsolateHandle(V8Runner* v8_runner);
  ~IsolateHandle();

  v8::Isolate* GetIsolate() const;

  void SetDefaultContext(v8::Local<v8::ObjectTemplate> global_template);
  ContextHandle* GetContextHandle() const;

  [[nodiscard]] v8::Local<v8::Value> RunCode(const char* code) const;
  void NotifyGC() const { isolate_->LowMemoryNotification(); }

 private:
  v8::Isolate* isolate_{nullptr};
  std::unique_ptr<v8::CppHeap> cpp_heap_;
  std::shared_ptr<v8::ArrayBuffer::Allocator> array_buffer_;
  std::unique_ptr<v8::Isolate::CreateParams> create_params_;
  std::unique_ptr<Scope> isolate_scope_;
  std::unique_ptr<embedder::V8PerIsolateData> per_isolate_data_;
  std::unique_ptr<ContextHandle> default_context_handle_;
};
}  // namespace qtv8
