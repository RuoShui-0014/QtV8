#pragma once

#include "absl/functional/any_invocable.h"
#include "absl/functional/function_ref.h"

namespace base {

template <typename T>
using Callback = absl::AnyInvocable<T>;

template <typename T>
using CallbackRef = absl::FunctionRef<T>;

}  // namespace base
