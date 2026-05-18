#pragma once

#include <cppgc/persistent.h>
#include <v8.h>

#include "src/embedder/scope_handle.h"

namespace embedder {
class V8PerContextData;
}

namespace qtv8 {

class IsolateHandle;

class ContextHandle {
 public:
  explicit ContextHandle(const std::shared_ptr<IsolateHandle>& isolate_handle);
  ~ContextHandle();

  [[nodiscard]] v8::Isolate* GetIsolate() const;
  [[nodiscard]] v8::Local<v8::Context> GetContext() const;
  void SetContext(v8::Local<v8::ObjectTemplate> global_template);

  [[nodiscard]] v8::Local<v8::Value> RunCode(const char* code);

  void Release() const;

 private:
  v8::Isolate* isolate_{nullptr};
  std::shared_ptr<IsolateHandle> isolate_handle_;
  embedder::ScopeHandle<v8::Context> default_context_;
  cppgc::Persistent<embedder::V8PerContextData> v8_per_context_data_;
};

}  // namespace qtv8
