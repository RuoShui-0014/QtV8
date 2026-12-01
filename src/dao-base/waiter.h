#pragma once

#include <atomic>
#include <optional>

#include "dao-base/result.h"

namespace dao::base {

template <typename T>
class LazyWaiter {
 public:
  LazyWaiter() = default;
  ~LazyWaiter() { Notify(); }

  LazyWaiter(const LazyWaiter&) = delete;
  LazyWaiter(LazyWaiter&&) = delete;
  LazyWaiter& operator=(const LazyWaiter&) = delete;
  LazyWaiter& operator=(LazyWaiter&&) = delete;

  void Wait() const { finished_.wait(false, std::memory_order_acquire); }

  dao::base::Result<T, void> GetValue() {
    if (value_.has_value()) {
      return std::exchange(value_, std::nullopt).value();
    }
    return dao::base::result_error;
  }

  dao::base::Result<T, void> WaitFor() {
    finished_.wait(false, std::memory_order_acquire);

    if (value_.has_value()) {
      return std::exchange(value_, std::nullopt).value();
    }
    return dao::base::result_error;
  }

  void SetValue(const T& value) {
    value_ = value;
    Notify();
  }

  void SetValue(T&& value) {
    value_ = std::move(value);
    Notify();
  }

  bool IsFinished() const { return finished_.load(std::memory_order_acquire); }
  void Notify() {
    finished_.store(true, std::memory_order_release);
    finished_.notify_one();
  }
  void Reset() { finished_.store(false, std::memory_order_relaxed); }

 private:
  std::atomic_bool finished_{false};
  std::optional<T> value_;
};

template <>
class LazyWaiter<void> {
 public:
  LazyWaiter() = default;
  ~LazyWaiter() { Notify(); }

  LazyWaiter(const LazyWaiter&) = delete;
  LazyWaiter(LazyWaiter&&) = delete;
  LazyWaiter& operator=(const LazyWaiter&) = delete;
  LazyWaiter& operator=(LazyWaiter&&) = delete;

  void Wait() const { finished_.wait(false, std::memory_order_acquire); }
  void Notify() {
    finished_.store(true, std::memory_order_release);
    finished_.notify_all();
  }
  bool IsFinished() const { return finished_.load(std::memory_order_acquire); }
  void Reset() { finished_.store(false, std::memory_order_relaxed); }

 private:
  std::atomic_bool finished_{false};
};

template <typename T>
class SpinWaiter {
 public:
  SpinWaiter() = default;
  ~SpinWaiter() { Notify(); }

  SpinWaiter(const SpinWaiter&) = delete;
  SpinWaiter(SpinWaiter&&) = delete;
  SpinWaiter& operator=(const SpinWaiter&) = delete;
  SpinWaiter& operator=(SpinWaiter&&) = delete;

  void Wait() const {
    while (!finished_.test(std::memory_order_acquire)) {
    }
  }

  dao::base::Result<T, void> GetValue() {
    if (value_.has_value()) {
      return std::exchange(value_, std::nullopt).value();
    }
    return dao::base::result_error;
  }

  dao::base::Result<T, void> WaitFor() {
    while (!finished_.test(std::memory_order_acquire)) {
    }
    if (value_.has_value()) {
      return std::exchange(value_, std::nullopt).value();
    }
    return dao::base::result_error;
  }

  void SetValue(const T& value) {
    value_ = value;
    Notify();
  }

  bool IsFinished() const { return finished_.test(std::memory_order_acquire); }
  void Notify() { finished_.test_and_set(std::memory_order_release); }
  void Reset() { finished_.clear(std::memory_order_relaxed); }

 private:
  std::atomic_flag finished_;
  std::optional<T> value_;
};

template <>
class SpinWaiter<void> {
 public:
  SpinWaiter() = default;
  ~SpinWaiter() { Notify(); }

  SpinWaiter(const SpinWaiter&) = delete;
  SpinWaiter(SpinWaiter&&) = delete;
  SpinWaiter& operator=(const SpinWaiter&) = delete;
  SpinWaiter& operator=(SpinWaiter&&) = delete;

  void Wait() {
    while (!finished_.test(std::memory_order_acquire)) {
    }
    Reset();
  }
  bool IsFinished() const { return finished_.test(std::memory_order_acquire); }
  void Notify() { finished_.test_and_set(std::memory_order_release); }
  void Reset() { finished_.clear(std::memory_order_relaxed); }

 private:
  std::atomic_flag finished_;
};

}  // namespace dao::base
