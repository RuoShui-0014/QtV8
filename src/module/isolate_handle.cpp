#include "module/isolate_handle.h"

#include "gui/run_manager.h"
#include "module/context_handle.h"
#include "module/initializer.h"
#include "run_loop/task_runner.h"
#include "v8-cppgc.h"
#include "v8_embedded/thread_state.h"
#include "v8_embedded/v8_foreground_task_runner.h"
#include "v8_embedded/v8_initialize.h"
#include "v8_embedded/v8_per_isolate_data.h"

namespace qtv8 {

IsolateHandle::IsolateHandle(RunManager* run_manager) {
  /* 初始化v8引擎 */
  if (auto& initializer{V8Initializer::GetInstance()}; !initializer.Inited()) {
    initializer.Init();
  }

  cpp_heap_ = v8::CppHeap::Create(V8Initializer::GetInstance().GetPlatform(),
                                  v8::CppHeapCreateParams{{}});
  embd::ThreadState::AttachThread(cpp_heap_->GetAllocationHandle(),
                                  cpp_heap_->GetHeapHandle());

  array_buffer_ = std::shared_ptr<v8::ArrayBuffer::Allocator>(
      v8::ArrayBuffer::Allocator::NewDefaultAllocator());
  create_params_ = std::make_unique<v8::Isolate::CreateParams>();
  create_params_->array_buffer_allocator = array_buffer_.get();
  // v8::Isolate::CreateParams::cpp_heap 的所有权会转移给 V8（V8 在 isolate
  // 销毁时释放它），因此这里必须 release()，否则会和 cpp_heap_ 重复释放。
  create_params_->cpp_heap = cpp_heap_.release();
  // V8 14.x removed embedder_wrapper_type_index/embedder_wrapper_object_index
  // create_params_->embedder_wrapper_type_index = 0;
  // create_params_->embedder_wrapper_object_index = 1;

  isolate_ = v8::Isolate::Allocate();
  auto uv_task_runner_ =
      dao::base::RefCounter<uv::TaskRunner>(run_manager->CreateTaskRunner());
  auto v8_best_effort_task_runner{
      std::make_shared<embd::V8ForegroundTaskRunner>(
          isolate_, uv_task_runner_, v8::TaskPriority::kBestEffort)};
  auto v8_user_visible_task_runner{
      std::make_shared<embd::V8ForegroundTaskRunner>(
          isolate_, uv_task_runner_, v8::TaskPriority::kUserVisible)};
  auto v8_user_blocking_task_runner{
      std::make_shared<embd::V8ForegroundTaskRunner>(
          isolate_, uv_task_runner_, v8::TaskPriority::kUserBlocking)};
  per_isolate_data_ = std::make_unique<embd::V8PerIsolateData>(
      isolate_, v8_best_effort_task_runner, v8_user_visible_task_runner,
      v8_user_blocking_task_runner, uv_task_runner_);
  v8::Isolate::Initialize(isolate_, *create_params_);
  embd::V8Initialize::InitializeIsolate(isolate_);
  isolate_scope_ = std::make_unique<Scope>(isolate_);
}

IsolateHandle::~IsolateHandle() {
  // 先释放 context（其 persistent handle 需要 isolate），再退出 isolate scope，
  // 最后才 Dispose isolate；否则 Isolate::Dispose() 会因 IsInUse() 失败而跳过。
  default_context_handle_.reset();
  isolate_scope_.reset();
  per_isolate_data_.reset();
  isolate_->Dispose();
  embd::ThreadState::DetachThread(embd::ThreadState::GetState());
}

v8::Isolate* IsolateHandle::GetIsolate() const {
  return isolate_;
}

void IsolateHandle::SetDefaultContext(
    const v8::Local<v8::ObjectTemplate> global_template) {
  default_context_handle_ =
      dao::base::RefCounter<ContextHandle>(new ContextHandle{this});
  default_context_handle_->SetContext(global_template);
}

ContextHandle* IsolateHandle::GetContextHandle() const {
  return default_context_handle_.get();
}

v8::Local<v8::Value> IsolateHandle::RunCode(const char* code) const {
  return {};
}

}  // namespace qtv8
