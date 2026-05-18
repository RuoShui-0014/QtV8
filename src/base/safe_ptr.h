#pragma once

#include "base/check.h"

namespace dao::base {

template <typename T>
  requires(!std::is_same_v<T, void>)
class SafePtr {
  T* ptr_{nullptr};

 public:
  SafePtr() = default;
  explicit SafePtr(T* ptr) : ptr_{ptr} {}
  ~SafePtr() { ptr_ = nullptr; }

  SafePtr(const SafePtr&) = delete;
  SafePtr(SafePtr&&) = delete;
  SafePtr& operator=(const SafePtr&) = delete;

  T& operator*() const {
    BT_DCHECK(ptr_ != nullptr);
    return *ptr_;
  }
  T* operator->() const {
    BT_DCHECK(ptr_ != nullptr);
    return ptr_;
  }

  T* Get() const { return ptr_; }
  T* GetSafePtr() const {
    BT_DCHECK(ptr_ != nullptr);
    return ptr_;
  }
  void Reset() { ptr_ = nullptr; }
  void Reset(T* ptr) { ptr_ = ptr; }
};

}
