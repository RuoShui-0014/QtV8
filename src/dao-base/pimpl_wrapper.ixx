module;

#include <utility>

export module dao.base:pimpl_wrapper;

export namespace dao::base {

template <typename _Type_>
class PimplWrapper {
 public:
  template <typename... Args>
  explicit PimplWrapper(Args&&... args)
      : ptr_{new _Type_(std::forward<Args>(args)...)} {}
  ~PimplWrapper() {
    delete ptr_;
    ptr_ = nullptr;
  }

  PimplWrapper(PimplWrapper&& other) noexcept
      : ptr_{std::exchange(other.ptr_, nullptr)} {}

  PimplWrapper& operator=(PimplWrapper&& other) noexcept {
    ptr_ = std::exchange(other.ptr_, nullptr);
    return *this;
  }

  PimplWrapper(const PimplWrapper&) = delete;
  PimplWrapper& operator=(const PimplWrapper&) = delete;

  void* operator new(size_t) = delete;
  void* operator new[](size_t) = delete;
  void operator delete(void*) = delete;
  void operator delete[](void*) = delete;

  bool operator==(_Type_* other) const { return ptr_ == other; }
  explicit operator bool() const { return !!ptr_; }
  _Type_* operator->() {
    BT_DCHECK(ptr_ != nullptr);
    return ptr_;
  }
  const _Type_* operator->() const {
    BT_DCHECK(ptr_ != nullptr);
    return ptr_;
  }

 private:
  _Type_* ptr_;
};

}  // namespace dao::base
