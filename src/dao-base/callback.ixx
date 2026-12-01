module;

#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"

export module dao.base:callback;

export namespace dao::base {

template <typename T>
using Callback = absl::AnyInvocable<T>;

template <typename T>
using CallbackRef = absl::FunctionRef<T>;

template <typename T>
concept CallbackType = requires {
  typename T::result_type;
  requires std::same_as<T, Callback<typename T::result_type>>;
};

}  // namespace dao::base