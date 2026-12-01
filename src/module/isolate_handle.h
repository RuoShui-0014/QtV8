#pragma once

#include "dao-base/ref_counter.h"
#include "v8.h"

namespace embd {
class V8PerIsolateData;
}

namespace qtv8 {

class RunManager;
class ContextHandle;

class IsolateHandle : public dao::base::ThreadSafeRefCounter<IsolateHandle> {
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

  explicit IsolateHandle(RunManager* run_manager);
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
  std::unique_ptr<embd::V8PerIsolateData> per_isolate_data_;
  dao::base::RefCounter<ContextHandle> default_context_handle_;
};
}  // namespace qtv8
