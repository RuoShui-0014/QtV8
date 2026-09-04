
#pragma once

#include <v8.h>

#include "base/config.h"
#include "v8-cppgc.h"

namespace cppgc {
class AllocationHandle;
class HeapHandle;
}  // namespace cppgc

namespace embd {

class BASE_EXPORT ThreadState final {
 public:
  inline cppgc::AllocationHandle& AllocationHandle() const {
    return *allocation_handle_;
  }

  inline cppgc::HeapHandle& HeapHandle() const { return *heap_handle_; }

  static void AttachThread(cppgc::AllocationHandle&, cppgc::HeapHandle&);
  static void DetachThread(ThreadState&);
  static ThreadState& GetState();
  static bool HasThreadState();

 private:
  ThreadState() = default;
  ThreadState(cppgc::AllocationHandle&, cppgc::HeapHandle&);

  cppgc::AllocationHandle* allocation_handle_{};
  cppgc::HeapHandle* heap_handle_{};
};

}  // namespace embd
