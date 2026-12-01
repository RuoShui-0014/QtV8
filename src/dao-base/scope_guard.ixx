export module dao.base:scope_guard;

import std;

export namespace dao::base {

template <typename _EnterFn_, typename _ExitFn_>
  requires(std::is_invocable_v<_EnterFn_> && std::is_invocable_v<_ExitFn_>)
class ScopeGuard {
 public:
  ScopeGuard(_EnterFn_ enter, _ExitFn_ exit) : exit_{std::move(exit)} {
    std::invoke(enter);
  }
  ~ScopeGuard() {
    if (active_) {
      std::invoke(exit_);
    }
  }

  ScopeGuard(ScopeGuard&& other) noexcept
      : exit_{std::move(other.exit_)}, active_{other.active_} {
    other.active_ = false;
  }

  void Release() noexcept { active_ = false; }

  ScopeGuard(const ScopeGuard&) = delete;
  ScopeGuard& operator=(const ScopeGuard&) = delete;

 private:
  _ExitFn_ exit_;
  bool active_{true};
};

}  // namespace dao::base
