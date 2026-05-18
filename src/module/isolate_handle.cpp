#include "src/module/isolate_handle.h"

#include <include/libplatform/libplatform.h>
#include <include/v8-cppgc.h>

#include "src/embedder/v8_initialize.h"
#include "src/embedder/v8_per_isolate_data.h"
#include "src/module/context_handle.h"
#include "src/module/initializer.h"
#include "src/module/qt_task_runner.h"

namespace qtv8 {

IsolateHandle::IsolateHandle(V8Runner* v8_runner) {
  /* 初始化v8引擎 */
  if (auto& initializer{V8Initializer::GetInstance()}; !initializer.Inited()) {
    initializer.Init();
  }

  cpp_heap_ = v8::CppHeap::Create(V8Initializer::GetInstance().GetPlatform(),
                                  v8::CppHeapCreateParams{{}});
  array_buffer_ = std::shared_ptr<v8::ArrayBuffer::Allocator>(
      v8::ArrayBuffer::Allocator::NewDefaultAllocator());
  create_params_ = std::make_unique<v8::Isolate::CreateParams>();
  create_params_->array_buffer_allocator = array_buffer_.get();
  create_params_->cpp_heap = cpp_heap_.get();
  // V8 14.x removed embedder_wrapper_type_index/embedder_wrapper_object_index

  isolate_ = v8::Isolate::Allocate();
  per_isolate_data_ = std::make_unique<embedder::V8PerIsolateData>(
      isolate_, std::make_shared<QtV8TaskRunner>(isolate_, v8_runner));
  v8::Isolate::Initialize(isolate_, *create_params_);
  embedder::V8Initialize::InitializeIsolate(isolate_);
  isolate_scope_ = std::make_unique<Scope>(isolate_);
}

IsolateHandle::~IsolateHandle() {
  default_context_handle_.reset();
  isolate_scope_.reset();
  per_isolate_data_.reset();
  isolate_->Dispose();
}

v8::Isolate* IsolateHandle::GetIsolate() const {
  return isolate_;
}

void IsolateHandle::SetDefaultContext(
    const v8::Local<v8::ObjectTemplate> global_template) {
  default_context_handle_ = std::make_unique<ContextHandle>(shared_from_this());
  default_context_handle_->SetContext(global_template);
}

ContextHandle* IsolateHandle::GetContextHandle() const {
  return default_context_handle_.get();
}

v8::Local<v8::Value> IsolateHandle::RunCode(const char* code) const {
  return {};
}

}  // namespace qtv8
