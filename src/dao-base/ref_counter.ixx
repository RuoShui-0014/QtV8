module;

#include <atomic>
#include <cstdint>
#include <type_traits>
#include <utility>

export module dao.base:ref_counter;

export namespace dao::base {

template <typename T>
class RefCounter;

template <typename T>
class ThreadSafeRefCounter {
 public:
  ThreadSafeRefCounter() = default;
  ~ThreadSafeRefCounter() = default;

  ThreadSafeRefCounter(const ThreadSafeRefCounter&) = delete;
  ThreadSafeRefCounter& operator=(const ThreadSafeRefCounter&) = delete;

  uint32_t UsedCount() { return ref_count_.load(); }

 private:
  friend class RefCounter<T>;

  static void add_ref(T* ptr) {
    if (ptr) {
      ptr->ref_count_.fetch_add(1, std::memory_order_relaxed);
    }
  }
  static void release(T* ptr) {
    if (ptr && ptr->ref_count_.fetch_sub(1, std::memory_order_release) == 1) {
      std::atomic_thread_fence(std::memory_order_acquire);
      delete ptr;
    }
  }

  std::atomic_uint32_t ref_count_{0};
};

template <typename T>
class ThreadUnsafeRefCounter {
 public:
  ThreadUnsafeRefCounter() = default;
  ~ThreadUnsafeRefCounter() = default;

  ThreadUnsafeRefCounter(const ThreadUnsafeRefCounter&) = delete;
  ThreadUnsafeRefCounter& operator=(const ThreadUnsafeRefCounter&) = delete;

 private:
  friend class RefCounter<T>;

  static void add_ref(T* ptr) {
    if (ptr) {
      ++ptr->ref_count_;
    }
  }
  static void release(T* ptr) {
    if (ptr && --ptr->ref_count_ == 0) {
      delete ptr;
    }
  }

  uint32_t ref_count_{0};
};

template <typename T>
concept IsRefCounted = std::is_base_of_v<ThreadSafeRefCounter<T>, T>;

template <typename T>
class RefCounter {
 public:
  RefCounter() noexcept = default;

  template <class U>
    requires std::is_convertible_v<U*, T*>
  explicit(false) RefCounter(U* ptr) noexcept : ptr_{ptr} {
    T::add_ref(ptr_);
  }

  RefCounter(const RefCounter& other) noexcept : ptr_{other.ptr_} {
    T::add_ref(ptr_);
  }

  constexpr RefCounter(RefCounter&& other) noexcept : ptr_{other.ptr_} {
    other.ptr_ = nullptr;
  }

  template <class U>
    requires std::is_convertible_v<U*, T*>
  explicit(false) RefCounter(const RefCounter<U>& other) noexcept
      : ptr_{other.get()} {
    T::add_ref(ptr_);
  }

  template <class U>
    requires std::is_convertible_v<U*, T*>
  explicit(false) constexpr RefCounter(RefCounter<U>&& other) noexcept
      : ptr_{other.get()} {
    other.reset();
  }

  ~RefCounter() noexcept { T::release(ptr_); }

  RefCounter& operator=(const RefCounter& other) noexcept {
    if (this != &other) {
      T::add_ref(other.ptr_);
      T* old = ptr_;
      ptr_ = other.ptr_;
      T::release(old);
    }
    return *this;
  }
  constexpr RefCounter& operator=(RefCounter&& other) noexcept {
    if (this != &other) {
      T* old = ptr_;
      ptr_ = other.ptr_;
      other.ptr_ = nullptr;
      T::release(old);
    }
    return *this;
  }

  template <class U>
    requires std::is_convertible_v<U*, T*>
  RefCounter& operator=(const RefCounter<U>& other) noexcept {
    T::add_ref(other.get());
    T* old = ptr_;
    ptr_ = other.get();
    T::release(old);
    return *this;
  }
  template <class U>
    requires std::is_convertible_v<U*, T*>
  constexpr RefCounter& operator=(RefCounter<U>&& other) noexcept {
    T* old = ptr_;
    ptr_ = other.get();
    other.reset();
    T::release(old);
    return *this;
  }

  T* Get() const noexcept { return ptr_; }
  T* get() const noexcept { return ptr_; }

  void Reset(T* ptr = nullptr) noexcept {
    T::add_ref(ptr);
    T* old = ptr_;
    ptr_ = ptr;
    T::release(old);
  }
  void reset(T* ptr = nullptr) noexcept {
    T::add_ref(ptr);
    T* old = ptr_;
    ptr_ = ptr;
    T::release(old);
  }

  void Swap(RefCounter& other) noexcept { std::swap(ptr_, other.ptr_); }
  void swap(RefCounter& other) noexcept { std::swap(ptr_, other.ptr_); }

  [[nodiscard]] T* Detach() noexcept {
    T* tmp = ptr_;
    ptr_ = nullptr;
    return tmp;
  }
  [[nodiscard]] T* detach() noexcept { return Detach(); }

  T& operator*() const noexcept { return *ptr_; }
  T* operator->() const noexcept { return ptr_; }
  explicit operator bool() const noexcept { return ptr_ != nullptr; }

  friend bool operator==(const RefCounter& a, const RefCounter& b) noexcept {
    return a.ptr_ == b.ptr_;
  }
  friend bool operator!=(const RefCounter& a, const RefCounter& b) noexcept {
    return a.ptr_ != b.ptr_;
  }

 private:
  T* ptr_{nullptr};
};

}  // namespace dao::base
