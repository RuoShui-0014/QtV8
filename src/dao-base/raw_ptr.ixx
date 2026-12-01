module;

#include "dao-base/check.h"

export module dao.base:raw_ptr;

export namespace dao::base {

template <typename T>
class RawPtr {
 public:
  RawPtr() = default;
  explicit(false) RawPtr(T* ptr) noexcept : ptr_{ptr} {}
  ~RawPtr() { ptr_ = nullptr; }

  explicit operator bool() const noexcept { return ptr_; }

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
    BT_CHECK(ptr_ != nullptr);
    return ptr_;
  }
  void Reset() { ptr_ = nullptr; }
  void Reset(T* ptr) { ptr_ = ptr; }
  T* Release() {
    T* ptr{ptr_};
    ptr_ = nullptr;
    return ptr;
  }

  T* get() const { return ptr_; }
  T* getSafePtr() const {
    BT_CHECK(ptr_ != nullptr);
    return ptr_;
  }
  void reset() { ptr_ = nullptr; }
  void reset(T* ptr) { ptr_ = ptr; }
  T* release() {
    T* ptr{ptr_};
    ptr_ = nullptr;
    return ptr;
  }

 private:
  T* ptr_{nullptr};
};

}  // namespace dao::base
