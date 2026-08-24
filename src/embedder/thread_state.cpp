#include "embedder/thread_state.h"

#include "v8-cppgc.h"

namespace embd {

constinit thread_local ThreadState* g_thread_state_{};

// static
ThreadState& ThreadState::GetState() {
  return *g_thread_state_;
}

bool ThreadState::HasThreadState() {
  return g_thread_state_ != nullptr;
}

// static
void ThreadState::AttachThread(cppgc::AllocationHandle& allocation_handle,
                               cppgc::HeapHandle& heap_handle) {
  g_thread_state_ = new ThreadState(allocation_handle, heap_handle);
}

// static
void ThreadState::DetachThread(ThreadState& thread_state_storage) {
  delete &thread_state_storage;
  g_thread_state_ = nullptr;
}

ThreadState::ThreadState(cppgc::AllocationHandle& allocation_handle,
                         cppgc::HeapHandle& heap_handle)
    : allocation_handle_(&allocation_handle), heap_handle_(&heap_handle) {}

}  // namespace embd
