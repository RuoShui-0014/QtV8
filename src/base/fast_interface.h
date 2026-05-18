#pragma once

#include <typeinfo>
#include <utility>

#include "base/check.h"

namespace base {

template <typename R>
struct FuncTraits;
template <typename R, typename... Args>
struct FuncTraits<R (*)(Args...)> {
  using RetType = R;
  using FuncPtr = R (*)(void*, Args...);
  FuncPtr func_ptr_;
  constexpr auto operator()(void* target, Args... args) -> R {
    DCHECK(func_ptr_ != nullptr)
    return func_ptr_(target, std::forward<Args>(args)...);
  }
};
template <typename R, typename... Args>
struct FuncTraits<R(Args...)> {
  using RetType = R;
  using FuncPtr = R (*)(void*, Args...);
  FuncPtr func_ptr_;
  constexpr auto operator()(void* target, Args... args) -> R {
    DCHECK(func_ptr_ != nullptr)
    return func_ptr_(target, std::forward<Args>(args)...);
  }
};

template <typename T, auto MemFun>
struct InterfaceBuilder;
template <typename T, typename R, typename... Args, R (T::*MemFun)(Args...)>
struct InterfaceBuilder<T, MemFun> {
  constexpr static R Invoke(void* target, Args... args) {
    return (static_cast<T*>(target)->*MemFun)(std::forward<Args>(args)...);
  }
};
template <typename T,
          typename R,
          typename... Args,
          R (T::*MemFun)(Args...) const>
struct InterfaceBuilder<T, MemFun> {
  constexpr static R Invoke(void* target, Args... args) {
    return (static_cast<const T*>(target)->*MemFun)(
        std::forward<Args>(args)...);
  }
};

template <typename _Type>
constexpr void* FitfMalloc() {
  return operator new(sizeof(_Type),
                      static_cast<std::align_val_t>(alignof(_Type)));
}
template <typename _Type>
constexpr void FitfFree(void* target) {
  operator delete(target, static_cast<std::align_val_t>(alignof(_Type)));
}

template <typename _Type>
  requires(std::is_destructible_v<_Type>)
constexpr static void FreeInvoke(void* target) {
  static_cast<_Type*>(target)->~_Type();
  FitfFree<_Type>(target);
}

template <typename _Fitf_>
class UniqueFitf {
 public:
  constexpr UniqueFitf() = default;
  constexpr explicit UniqueFitf(std::nullptr_t) {}
  constexpr UniqueFitf(UniqueFitf&& other) noexcept {
    itf_ = std::exchange(other.itf_, {});
  }
  ~UniqueFitf() {
    if (*this) {
      itf_.FitfFree();
      itf_ = {};
    }
  }

  UniqueFitf& operator=(UniqueFitf&& right) noexcept {
    if (this != &right) {
      if (*this) {
        itf_.FitfFree();
      }
      itf_ = std::exchange(right.itf_, {});
    }
    return *this;
  }

  UniqueFitf(const UniqueFitf&) = delete;
  UniqueFitf& operator=(const UniqueFitf&) = delete;

  explicit operator bool() const { return itf_.target_; }
  constexpr _Fitf_* operator->() { return &itf_; }
  constexpr const _Fitf_* operator->() const { return &itf_; }

  void Reset() {
    if (*this) {
      itf_.FitfFree();
      itf_ = {};
    }
  }

  constexpr _Fitf_* get() { return &itf_; }
  constexpr const _Fitf_* get() const { return &itf_; }

  constexpr _Fitf_& Get() { return itf_; }
  constexpr _Fitf_& Get() const { return itf_; }

  template <typename _Type>
  bool Check() const {
    return itf_.template Check<_Type>();
  }
  template <typename _Type>
  _Type* Cast() const {
    return itf_.template Cast<_Type>();
  }
  constexpr const std::type_info& TypeInfo() const { return itf_.TypeInfo(); }

 private:
  template <typename _Fitf, typename _Type, typename... _Args>
  friend UniqueFitf<_Fitf> MakeFitf(_Args&&... args);
  template <typename _Type>
  static UniqueFitf Make(_Type* instance) {
    _Fitf_ fitf{_Fitf_::template MakeInterface<_Type>(instance)};
    return UniqueFitf{fitf};
  }
  explicit UniqueFitf(_Fitf_& t) : itf_{t} {}
  _Fitf_ itf_{};
};

template <typename _Fitf_, typename _Type_, typename... _Args>
UniqueFitf<_Fitf_> MakeFitf(_Args&&... args) {
  _Type_* target{new (FitfMalloc<_Type_>())
                     _Type_(std::forward<_Args>(args)...)};
  return UniqueFitf<_Fitf_>::Make(target);
}

#define FITF_POINTER_APPLY(x) FITF_POINTER x
#define FITF_METHOD_APPLY(x) FITF_METHOD x

#define FITF_POINTER(FunName, FunPtr)                             \
  template <typename T, typename Sig>                             \
  struct Has##FunName;                                            \
  template <typename T, typename R, typename... Args>             \
  struct Has##FunName<T, R(Args...)> {                            \
    static constexpr bool value = std::is_void_v<T> || requires { \
      {                                                           \
        std::declval<T&>().FunName(std::declval<Args>()...)       \
      } -> std::same_as<R>;                                       \
    };                                                            \
  };                                                              \
  static_assert(Has##FunName<_Type_, FunPtr>::value,              \
                "has no T::" #FunName " function.");              \
  base::FuncTraits<FunPtr> FunName##_{                            \
      &base::InterfaceBuilder<_Type_, &_Type_::FunName>::Invoke};

#define FITF_METHOD(FunName, FunPtr)                                   \
  template <typename... _Args>                                         \
  auto FunName(_Args&&... args) -> base::FuncTraits<FunPtr>::RetType { \
    return table_->FunName##_(target_, std::forward<_Args>(args)...);  \
  }

#define FITF_DEFINE(Name, ...)                                               \
  class Name final {                                                         \
   private:                                                                  \
    template <typename _Type_>                                               \
    struct Name##Table final {                                               \
      constexpr static Name##Table GetTable() { return Name##Table{}; }      \
      base::FuncTraits<void()> Name_free_{&base::FreeInvoke<_Type_>};        \
      PP_FOR_EACH(FITF_POINTER_APPLY, __VA_ARGS__)                           \
    };                                                                       \
    using Table = Name##Table<void>;                                         \
    void* target_{nullptr};                                                  \
    Table* table_{nullptr};                                                  \
    std::type_info* type_info_{nullptr};                                     \
    constexpr Name() = default;                                              \
    constexpr Name(void* target, Table* table, std::type_info* type_info)    \
        : target_{target}, table_{table}, type_info_{type_info} {}           \
    void FitfFree() const { return table_->Name_free_(target_); }            \
    friend base::UniqueFitf<Name>;                                           \
                                                                             \
   public:                                                                   \
    constexpr ~Name() {                                                      \
      target_ = nullptr;                                                     \
      table_ = nullptr;                                                      \
      type_info_ = nullptr;                                                  \
    }                                                                        \
    constexpr Name* operator->() noexcept { return this; }                   \
    template <typename _Type>                                                \
    constexpr bool Check() const noexcept {                                  \
      return target_ ? typeid(_Type) == *type_info_ : false;                 \
    }                                                                        \
    template <typename _Type>                                                \
    constexpr _Type* Cast() const noexcept {                                 \
      return Check<_Type>() ? static_cast<_Type*>(target_) : nullptr;        \
    }                                                                        \
    constexpr const std::type_info& TypeInfo() const { return *type_info_; } \
    PP_FOR_EACH(FITF_METHOD_APPLY, __VA_ARGS__)                              \
    constexpr static Name MakeNull() { return {}; }                          \
    template <typename _Type>                                                \
      requires(!std::is_void_v<_Type>)                                       \
    static Name MakeInterface(_Type* target) {                               \
      constexpr static Name##Table<_Type> table{                             \
          Name##Table<_Type>::GetTable()};                                   \
      return Name{                                                           \
          target,                                                            \
          reinterpret_cast<Table*>(const_cast<Name##Table<_Type>*>(&table)), \
          const_cast<std::type_info*>(&typeid(_Type))};                      \
    }                                                                        \
  };

#define FITF_TABLE(Name, ...)                                         \
  template <typename _Type_>                                          \
  struct Name##Table final {                                          \
    constexpr static Name##Table GetTable() { return Name##Table{}; } \
    base::FuncTraits<void()> Name_free_{&base::FreeInvoke<_Type_>};   \
    __VA_ARGS__                                                       \
  };

#define FITF_INTERFACE(Name, ...)                                            \
  class Name final {                                                         \
   private:                                                                  \
    using Table = Name##Table<void>;                                         \
    void* target_{nullptr};                                                  \
    Table* table_{nullptr};                                                  \
    std::type_info* type_info_{nullptr};                                     \
    constexpr Name() = default;                                              \
    constexpr Name(void* target, Table* table, std::type_info* type_info)    \
        : target_{target}, table_{table}, type_info_{type_info} {}           \
    void FitfFree() { return table_->Name_free_(target_); }                  \
    friend base::UniqueFitf<Name>;                                           \
                                                                             \
   public:                                                                   \
    constexpr ~Name() {                                                      \
      target_ = nullptr;                                                     \
      table_ = nullptr;                                                      \
      type_info_ = nullptr;                                                  \
    }                                                                        \
    constexpr Name* operator->() { return this; }                            \
    template <typename _Type>                                                \
    constexpr bool IsType() const {                                          \
      return type_info_ ? typeid(_Type) == *type_info_ : false;              \
    }                                                                        \
    template <typename _Type>                                                \
    constexpr _Type* Cast() const {                                          \
      return IsType<_Type>() ? static_cast<_Type*>(target_) : nullptr;       \
    }                                                                        \
    constexpr const std::type_info& TypeInfo() const { return *type_info_; } \
    __VA_ARGS__                                                              \
    constexpr static Name MakeNull() { return {}; }                          \
    template <typename _Type>                                                \
      requires(!std::is_void_v<_Type>)                                       \
    static Name MakeInterface(_Type* target) {                               \
      constexpr static Name##Table<_Type> table{                             \
          Name##Table<_Type>::GetTable()};                                   \
      return Name{                                                           \
          target,                                                            \
          reinterpret_cast<Table*>(const_cast<Name##Table<_Type>*>(&table)), \
          const_cast<std::type_info*>(&typeid(_Type))};                      \
    }                                                                        \
  };

// ---------------------------
// PP_NARGS (0..64) and PP_FOR_EACH (1..64)
// Supports 0..64 args. If you need >64, extend similarly.
// ---------------------------
#define PP_CAT(a, b) a##b
#define PP_CAT_EXPAND(a, b) PP_CAT(a, b)

#define PP_NARGS(...) PP_NARGS_IMPL(__VA_ARGS__, PP_RSEQ_N())
#define PP_NARGS_IMPL(...) PP_ARG_N(__VA_ARGS__)
#define PP_ARG_N(_1, _2, _3, _4, _5, _6, _7, _8, _9, _10, _11, _12, _13, _14, \
                 _15, _16, _17, _18, _19, _20, _21, _22, _23, _24, _25, _26,  \
                 _27, _28, _29, _30, _31, _32, _33, _34, _35, _36, _37, _38,  \
                 _39, _40, _41, _42, _43, _44, _45, _46, _47, _48, _49, _50,  \
                 _51, _52, _53, _54, _55, _56, _57, _58, _59, _60, _61, _62,  \
                 _63, _64, N, ...)                                            \
  N
#define PP_RSEQ_N()                                                           \
  64, 63, 62, 61, 60, 59, 58, 57, 56, 55, 54, 53, 52, 51, 50, 49, 48, 47, 46, \
      45, 44, 43, 42, 41, 40, 39, 38, 37, 36, 35, 34, 33, 32, 31, 30, 29, 28, \
      27, 26, 25, 24, 23, 22, 21, 20, 19, 18, 17, 16, 15, 14, 13, 12, 11, 10, \
      9, 8, 7, 6, 5, 4, 3, 2, 1, 0

// PP_FOR_EACH_N definitions (1..64)
#define PP_FOR_EACH_1(F, A) F(A)
#define PP_FOR_EACH_2(F, A, ...) F(A) PP_FOR_EACH_1(F, __VA_ARGS__)
#define PP_FOR_EACH_3(F, A, ...) F(A) PP_FOR_EACH_2(F, __VA_ARGS__)
#define PP_FOR_EACH_4(F, A, ...) F(A) PP_FOR_EACH_3(F, __VA_ARGS__)
#define PP_FOR_EACH_5(F, A, ...) F(A) PP_FOR_EACH_4(F, __VA_ARGS__)
#define PP_FOR_EACH_6(F, A, ...) F(A) PP_FOR_EACH_5(F, __VA_ARGS__)
#define PP_FOR_EACH_7(F, A, ...) F(A) PP_FOR_EACH_6(F, __VA_ARGS__)
#define PP_FOR_EACH_8(F, A, ...) F(A) PP_FOR_EACH_7(F, __VA_ARGS__)
#define PP_FOR_EACH_9(F, A, ...) F(A) PP_FOR_EACH_8(F, __VA_ARGS__)
#define PP_FOR_EACH_10(F, A, ...) F(A) PP_FOR_EACH_9(F, __VA_ARGS__)
#define PP_FOR_EACH_11(F, A, ...) F(A) PP_FOR_EACH_10(F, __VA_ARGS__)
#define PP_FOR_EACH_12(F, A, ...) F(A) PP_FOR_EACH_11(F, __VA_ARGS__)
#define PP_FOR_EACH_13(F, A, ...) F(A) PP_FOR_EACH_12(F, __VA_ARGS__)
#define PP_FOR_EACH_14(F, A, ...) F(A) PP_FOR_EACH_13(F, __VA_ARGS__)
#define PP_FOR_EACH_15(F, A, ...) F(A) PP_FOR_EACH_14(F, __VA_ARGS__)
#define PP_FOR_EACH_16(F, A, ...) F(A) PP_FOR_EACH_15(F, __VA_ARGS__)
#define PP_FOR_EACH_17(F, A, ...) F(A) PP_FOR_EACH_16(F, __VA_ARGS__)
#define PP_FOR_EACH_18(F, A, ...) F(A) PP_FOR_EACH_17(F, __VA_ARGS__)
#define PP_FOR_EACH_19(F, A, ...) F(A) PP_FOR_EACH_18(F, __VA_ARGS__)
#define PP_FOR_EACH_20(F, A, ...) F(A) PP_FOR_EACH_19(F, __VA_ARGS__)
#define PP_FOR_EACH_21(F, A, ...) F(A) PP_FOR_EACH_20(F, __VA_ARGS__)
#define PP_FOR_EACH_22(F, A, ...) F(A) PP_FOR_EACH_21(F, __VA_ARGS__)
#define PP_FOR_EACH_23(F, A, ...) F(A) PP_FOR_EACH_22(F, __VA_ARGS__)
#define PP_FOR_EACH_24(F, A, ...) F(A) PP_FOR_EACH_23(F, __VA_ARGS__)
#define PP_FOR_EACH_25(F, A, ...) F(A) PP_FOR_EACH_24(F, __VA_ARGS__)
#define PP_FOR_EACH_26(F, A, ...) F(A) PP_FOR_EACH_25(F, __VA_ARGS__)
#define PP_FOR_EACH_27(F, A, ...) F(A) PP_FOR_EACH_26(F, __VA_ARGS__)
#define PP_FOR_EACH_28(F, A, ...) F(A) PP_FOR_EACH_27(F, __VA_ARGS__)
#define PP_FOR_EACH_29(F, A, ...) F(A) PP_FOR_EACH_28(F, __VA_ARGS__)
#define PP_FOR_EACH_30(F, A, ...) F(A) PP_FOR_EACH_29(F, __VA_ARGS__)
#define PP_FOR_EACH_31(F, A, ...) F(A) PP_FOR_EACH_30(F, __VA_ARGS__)
#define PP_FOR_EACH_32(F, A, ...) F(A) PP_FOR_EACH_31(F, __VA_ARGS__)
#define PP_FOR_EACH_33(F, A, ...) F(A) PP_FOR_EACH_32(F, __VA_ARGS__)
#define PP_FOR_EACH_34(F, A, ...) F(A) PP_FOR_EACH_33(F, __VA_ARGS__)
#define PP_FOR_EACH_35(F, A, ...) F(A) PP_FOR_EACH_34(F, __VA_ARGS__)
#define PP_FOR_EACH_36(F, A, ...) F(A) PP_FOR_EACH_35(F, __VA_ARGS__)
#define PP_FOR_EACH_37(F, A, ...) F(A) PP_FOR_EACH_36(F, __VA_ARGS__)
#define PP_FOR_EACH_38(F, A, ...) F(A) PP_FOR_EACH_37(F, __VA_ARGS__)
#define PP_FOR_EACH_39(F, A, ...) F(A) PP_FOR_EACH_38(F, __VA_ARGS__)
#define PP_FOR_EACH_40(F, A, ...) F(A) PP_FOR_EACH_39(F, __VA_ARGS__)
#define PP_FOR_EACH_41(F, A, ...) F(A) PP_FOR_EACH_40(F, __VA_ARGS__)
#define PP_FOR_EACH_42(F, A, ...) F(A) PP_FOR_EACH_41(F, __VA_ARGS__)
#define PP_FOR_EACH_43(F, A, ...) F(A) PP_FOR_EACH_42(F, __VA_ARGS__)
#define PP_FOR_EACH_44(F, A, ...) F(A) PP_FOR_EACH_43(F, __VA_ARGS__)
#define PP_FOR_EACH_45(F, A, ...) F(A) PP_FOR_EACH_44(F, __VA_ARGS__)
#define PP_FOR_EACH_46(F, A, ...) F(A) PP_FOR_EACH_45(F, __VA_ARGS__)
#define PP_FOR_EACH_47(F, A, ...) F(A) PP_FOR_EACH_46(F, __VA_ARGS__)
#define PP_FOR_EACH_48(F, A, ...) F(A) PP_FOR_EACH_47(F, __VA_ARGS__)
#define PP_FOR_EACH_49(F, A, ...) F(A) PP_FOR_EACH_48(F, __VA_ARGS__)
#define PP_FOR_EACH_50(F, A, ...) F(A) PP_FOR_EACH_49(F, __VA_ARGS__)
#define PP_FOR_EACH_51(F, A, ...) F(A) PP_FOR_EACH_50(F, __VA_ARGS__)
#define PP_FOR_EACH_52(F, A, ...) F(A) PP_FOR_EACH_51(F, __VA_ARGS__)
#define PP_FOR_EACH_53(F, A, ...) F(A) PP_FOR_EACH_52(F, __VA_ARGS__)
#define PP_FOR_EACH_54(F, A, ...) F(A) PP_FOR_EACH_53(F, __VA_ARGS__)
#define PP_FOR_EACH_55(F, A, ...) F(A) PP_FOR_EACH_54(F, __VA_ARGS__)
#define PP_FOR_EACH_56(F, A, ...) F(A) PP_FOR_EACH_55(F, __VA_ARGS__)
#define PP_FOR_EACH_57(F, A, ...) F(A) PP_FOR_EACH_56(F, __VA_ARGS__)
#define PP_FOR_EACH_58(F, A, ...) F(A) PP_FOR_EACH_57(F, __VA_ARGS__)
#define PP_FOR_EACH_59(F, A, ...) F(A) PP_FOR_EACH_58(F, __VA_ARGS__)
#define PP_FOR_EACH_60(F, A, ...) F(A) PP_FOR_EACH_59(F, __VA_ARGS__)
#define PP_FOR_EACH_61(F, A, ...) F(A) PP_FOR_EACH_60(F, __VA_ARGS__)
#define PP_FOR_EACH_62(F, A, ...) F(A) PP_FOR_EACH_61(F, __VA_ARGS__)
#define PP_FOR_EACH_63(F, A, ...) F(A) PP_FOR_EACH_62(F, __VA_ARGS__)
#define PP_FOR_EACH_64(F, A, ...) F(A) PP_FOR_EACH_63(F, __VA_ARGS__)

// Choose correct FOR_EACH based on count
#define PP_FOR_EACH(F, ...) \
  PP_CAT_EXPAND(PP_FOR_EACH_, PP_NARGS(__VA_ARGS__))(F, __VA_ARGS__)

}  // namespace base
