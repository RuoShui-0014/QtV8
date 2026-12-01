module;

#include "dao-base/check.h"

export module dao.base:result;

import std;

export namespace dao::base {

struct ValueTag {
} constexpr result_value;
struct ErrorTag {
} constexpr result_error;

template <typename _Value_, typename _Error_>
class Result;

template <typename _Value_>
  requires(!std::is_same_v<_Value_, void>)
class [[nodiscard]] Result<_Value_, void> {
 public:
  constexpr Result() noexcept = default;
  constexpr Result([[maybe_unused]] ErrorTag tag) noexcept {}
  constexpr explicit(false) Result(_Value_ value) noexcept
      : value_{std::move(value)}, has_value_{true} {}
  ~Result() {
    if (has_value_) {
      value_.~_Value_();
      has_value_ = false;
    }
  }

  Result(Result&& other) noexcept {
    if (other.has_value_) {
      new (&value_) _Value_(std::move(other.value_));
    }
    has_value_ = other.has_value_;
  }
  Result& operator=(Result&& other) noexcept {
    if (has_value_) {
      value_.~_Value_();
    }
    if (other.has_value_) {
      new (&value_) _Value_(std::move(other.value_));
    }
    has_value_ = other.has_value_;
    return *this;
  }

  Result(const Result&) = delete;

  explicit operator bool() const noexcept { return has_value_; }

  bool HasValue() const noexcept { return has_value_; }

  _Value_& Value() {
    BT_CHECK(has_value_);
    return value_;
  }
  const _Value_& Value() const {
    BT_CHECK(has_value_);
    return value_;
  }

  template <typename _ValueCallback>
    requires(std::is_invocable_v<_ValueCallback, _Value_>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback) & {
    if (has_value_) {
      return std::invoke(std::forward<_ValueCallback>(value_callback), value_);
    }

    using result_t = std::invoke_result_t<_ValueCallback, _Value_&>;
    if constexpr (!std::is_void_v<result_t>) {
      return result_t{};
    }
  }
  template <typename _ValueCallback>
    requires(std::is_invocable_v<_ValueCallback, const _Value_>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback) const& {
    if (has_value_) {
      return std::invoke(std::forward<_ValueCallback>(value_callback), value_);
    }

    using result_t = std::invoke_result_t<_ValueCallback, _Value_&>;
    if constexpr (!std::is_void_v<result_t>) {
      return result_t{};
    }
  }
  template <typename _ValueCallback>
    requires(std::is_invocable_v<_ValueCallback, _Value_&&>)
  constexpr decltype(auto) Then(_ValueCallback&& error_callback) && {
    if (has_value_) {
      return std::invoke(std::forward<_ValueCallback>(error_callback),
                         std::move(value_));
    }

    using result_t = std::invoke_result_t<_ValueCallback, _Value_&&>;
    if constexpr (!std::is_void_v<result_t>) {
      return result_t{};
    }
  }

  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, _Value_> &&
             std::is_invocable_v<_ErrorCallback, void>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) & {
    using VResult = std::invoke_result_t<_ValueCallback, _Value_>;
    using EResult = std::invoke_result_t<_ErrorCallback, void>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (has_value_) {
        std::invoke(std::forward<_ValueCallback>(value_callback), value_);
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback));
    } else {
      if (has_value_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback), value_)};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback))};
    }
  }
  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, const _Value_> &&
             std::is_invocable_v<_ErrorCallback, void>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) const& {
    using VResult = std::invoke_result_t<_ValueCallback, const _Value_>;
    using EResult = std::invoke_result_t<_ErrorCallback, void>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (has_value_) {
        std::invoke(std::forward<_ValueCallback>(value_callback), value_);
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback));
    } else {
      if (has_value_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback), value_)};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback))};
    }
  }
  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, _Value_&&> &&
             std::is_invocable_v<_ErrorCallback, void>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) && {
    using VResult = std::invoke_result_t<_ValueCallback, _Value_&&>;
    using EResult = std::invoke_result_t<_ErrorCallback, void>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (has_value_) {
        std::invoke(std::forward<_ValueCallback>(value_callback),
                    std::move(value_));
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback));
    } else {
      if (has_value_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback),
                        std::move(value_))};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback))};
    }
  }

 private:
  union {
    _Value_ value_;
  };
  bool has_value_{false};
};

template <typename _Error_>
  requires(!std::is_same_v<_Error_, void>)
class [[nodiscard]] Result<void, _Error_> {
 public:
  constexpr Result() noexcept = default;
  constexpr Result([[maybe_unused]] ValueTag tag) noexcept {}
  constexpr explicit(false) Result(_Error_ e) noexcept
      : error_{std::move(e)}, has_error_{true} {}
  Result(Result&& other) noexcept {
    if (other.has_error_) {
      new (&error_) _Error_(std::move(other.error_));
    }
    has_error_ = other.has_error_;
  }
  ~Result() {
    if (has_error_) {
      error_.~_Error_();
      has_error_ = false;
    }
  }

  Result& operator=(Result&& other) noexcept {
    if (has_error_) {
      error_.~_Error_();
    }
    if (other.has_error_) {
      new (&error_) _Error_(std::move(other.error_));
    }
    has_error_ = other.has_error_;
    return *this;
  }

  Result(const Result&) = delete;

  explicit operator bool() const noexcept { return !has_error_; }

  bool HasError() const noexcept { return has_error_; }

  _Error_& Error() { return error_; }
  const _Error_& Error() const {
    BT_CHECK(has_error_);
    return error_;
  }

  template <typename _ErrorCallback>
    requires(std::is_invocable_v<_ErrorCallback, _Error_>)
  constexpr decltype(auto) Then(_ErrorCallback&& error_callback) & {
    if (has_error_) {
      return std::invoke(std::forward<_ErrorCallback>(error_callback), error_);
    }

    using result_t = std::invoke_result_t<_ErrorCallback, _Error_&>;
    if constexpr (!std::is_void_v<result_t>) {
      return result_t{};
    }
  }
  template <typename _ErrorCallback>
    requires(std::is_invocable_v<_ErrorCallback, const _Error_>)
  constexpr decltype(auto) Then(_ErrorCallback&& error_callback) const& {
    if (has_error_) {
      return std::invoke(std::forward<_ErrorCallback>(error_callback), error_);
    }

    using result_t = std::invoke_result_t<_ErrorCallback, _Error_&>;
    if constexpr (!std::is_void_v<result_t>) {
      return result_t{};
    }
  }
  template <typename _ErrorCallback>
    requires(std::is_invocable_v<_ErrorCallback, _Error_&&>)
  constexpr decltype(auto) Then(_ErrorCallback&& error_callback) && {
    if (has_error_) {
      return std::invoke(std::forward<_ErrorCallback>(error_callback),
                         std::move(error_));
    }

    using result_t = std::invoke_result_t<_ErrorCallback, _Error_&&>;
    if constexpr (!std::is_void_v<result_t>) {
      return result_t{};
    }
  }

  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, void> &&
             std::is_invocable_v<_ErrorCallback, _Error_>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) & {
    using VResult = std::invoke_result_t<_ValueCallback, void>;
    using EResult = std::invoke_result_t<_ErrorCallback, _Error_>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (!has_error_) {
        std::invoke(std::forward<_ValueCallback>(value_callback));
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback), error_);
    } else {
      if (!has_error_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback))};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback), error_)};
    }
  }
  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, void> &&
             std::is_invocable_v<_ErrorCallback, const _Error_>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) const& {
    using VResult = std::invoke_result_t<_ValueCallback, void>;
    using EResult = std::invoke_result_t<_ErrorCallback, const _Error_>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (!has_error_) {
        std::invoke(std::forward<_ValueCallback>(value_callback));
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback), error_);
    } else {
      if (!has_error_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback))};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback), error_)};
    }
  }
  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, void> &&
             std::is_invocable_v<_ErrorCallback, _Error_&&>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) && {
    using VResult = std::invoke_result_t<_ValueCallback, void>;
    using EResult = std::invoke_result_t<_ErrorCallback, _Error_&&>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (!has_error_) {
        std::invoke(std::forward<_ValueCallback>(value_callback));
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback),
                  std::move(error_));
    } else {
      if (!has_error_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback))};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback),
                      std::move(error_))};
    }
  }

 private:
  union {
    _Error_ error_;
  };
  bool has_error_{false};
};

template <typename _Value_, typename _Error_>
class [[nodiscard]] Result {
 public:
  constexpr Result([[maybe_unused]] ValueTag tag, _Value_ t) noexcept
      : value_{std::move(t)}, has_value_{true} {}
  constexpr Result([[maybe_unused]] ErrorTag tag, _Error_ e) noexcept
      : error_{std::move(e)}, has_value_{false} {}

  template <typename U = _Value_>
    requires(!std::same_as<U, _Error_>)
  constexpr explicit(false) Result(_Value_ t) noexcept
      : value_{std::move(t)}, has_value_{true} {}
  template <typename U = _Error_>
    requires(!std::same_as<U, _Value_>)
  constexpr explicit(false) Result(_Error_ e) noexcept
      : error_{std::move(e)}, has_value_{false} {}

  ~Result() {
    if (has_value_) {
      value_.~_Value_();
    } else {
      error_.~_Error_();
    }
  }

  Result(Result&& other) noexcept {
    if (other.has_value_) {
      new (&value_) _Value_(std::move(other.value_));
    } else {
      new (&error_) _Error_(std::move(other.error_));
    }
    has_value_ = other.has_value_;
  }
  Result& operator=(Result&& other) noexcept {
    if (has_value_) {
      value_.~_Value_();
    } else {
      error_.~_Error_();
    }
    if (other.has_value_) {
      new (&value_) _Value_(std::move(other.value_));
    } else {
      new (&error_) _Error_(std::move(other.error_));
    }
    has_value_ = other.has_value_;
    return *this;
  }

  Result(const Result&) = delete;

  explicit operator bool() const noexcept { return has_value_; }

  bool HasValue() const noexcept { return has_value_; }
  bool HasError() const noexcept { return !has_value_; }

  _Value_& Value() {
    BT_CHECK(has_value_);
    return value_;
  }
  _Error_& Error() {
    BT_CHECK(!has_value_);
    return error_;
  }

  const _Value_& Value() const {
    BT_CHECK(has_value_);
    return value_;
  }
  const _Error_& Error() const {
    BT_CHECK(!has_value_);
    return error_;
  }

  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, _Value_> &&
             std::is_invocable_v<_ErrorCallback, _Error_>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) & {
    using VResult = std::invoke_result_t<_ValueCallback, _Value_>;
    using EResult = std::invoke_result_t<_ErrorCallback, _Error_>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (has_value_) {
        std::invoke(std::forward<_ValueCallback>(value_callback), value_);
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback), error_);
    } else {
      if (has_value_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback), value_)};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback), error_)};
    }
  }

  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, const _Value_> &&
             std::is_invocable_v<_ErrorCallback, const _Error_>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) const& {
    using VResult = std::invoke_result_t<_ValueCallback, const _Value_>;
    using EResult = std::invoke_result_t<_ErrorCallback, const _Error_>;

    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (has_value_) {
        std::invoke(std::forward<_ValueCallback>(value_callback), value_);
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback), error_);
    } else {
      if (has_value_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback), value_)};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback), error_)};
    }
  }

  template <typename _ValueCallback, typename _ErrorCallback>
    requires(std::is_invocable_v<_ValueCallback, _Value_&&> &&
             std::is_invocable_v<_ErrorCallback, _Error_&&>)
  constexpr decltype(auto) Then(_ValueCallback&& value_callback,
                                _ErrorCallback&& error_callback) && {
    using VResult = std::invoke_result_t<_ValueCallback, _Value_&&>;
    using EResult = std::invoke_result_t<_ErrorCallback, _Error_&&>;
    if constexpr (std::is_same_v<VResult, void> &&
                  std::is_same_v<EResult, void>) {
      if (has_value_) {
        std::invoke(std::forward<_ValueCallback>(value_callback),
                    std::move(value_));
        return;
      }
      std::invoke(std::forward<_ErrorCallback>(error_callback),
                  std::move(error_));
    } else {
      if (has_value_) {
        return dao::base::Result<VResult, EResult>{
            dao::base::result_value,
            std::invoke(std::forward<_ValueCallback>(value_callback),
                        std::move(value_))};
      }
      return dao::base::Result<VResult, EResult>{
          dao::base::result_error,
          std::invoke(std::forward<_ErrorCallback>(error_callback),
                      std::move(error_))};
    }
  }

 private:
  union {
    _Value_ value_;
    _Error_ error_;
  };
  bool has_value_;
};

}  // namespace dao::base
