#pragma once

#include <cppgc/persistent.h>
#include <v8.h>

#include "dao/base/ref_counter.h"
#include "v8_embedded/scope_handle.h"
#include "v8_embedded/script_state.h"

namespace embedder {
class V8PerContextData;
}

namespace qtv8 {

class IsolateHandle;

class ContextHandle : public dao::base::ThreadSafeRefCounter<ContextHandle> {
 public:
  explicit ContextHandle(IsolateHandle* isolate_handle);
  ~ContextHandle();

  [[nodiscard]] v8::Isolate* GetIsolate() const;
  [[nodiscard]] v8::Local<v8::Context> GetContext() const;
  void SetContext(v8::Local<v8::ObjectTemplate> global_template);

  [[nodiscard]] v8::Local<v8::Value> RunCode(const char* code);

  void Release() const;

 private:
  v8::Isolate* isolate_{nullptr};
  // 指向拥有者 IsolateHandle 的非拥有指针：ContextHandle 由 IsolateHandle 持有，
  // 若这里再放一个 RefCounter<IsolateHandle> 会形成强引用环，导致
  // IsolateHandle（以及 v8::Isolate）永远不会被释放。
  IsolateHandle* isolate_handle_{nullptr};
  cppgc::Persistent<embd::ScriptState> script_state_;
  embd::ScopeHandle<v8::Context> default_context_;
  // cppgc::Persistent<embd::V8PerContextData> v8_per_context_data_;
};

}  // namespace qtv8
