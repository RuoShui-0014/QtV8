#pragma once

#include "base/result.h"
#include "embedder/script_state.h"
#include "embedder/v8_binding.h"

namespace embd {

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto CheckOrCastReadValue(const v8::Local<v8::Value> value)
    -> base::Result<v8::Local<T>, bool> {
  if constexpr (std::is_same_v<T, v8::Object>) {
    if (!value->IsObject()) {
      return false;
    }
  } else if constexpr (std::is_same_v<T, v8::Function>) {
    if (!value->IsFunction()) {
      return false;
    }
  } else if constexpr (std::is_same_v<T, v8::Array>) {
    if (!value->IsArray()) {
      return false;
    }
  } else if constexpr (std::is_same_v<T, v8::Name>) {
    if (!value->IsName()) {
      return false;
    }
  } else if constexpr (std::is_same_v<T, v8::String>) {
    if (!value->IsString()) {
      return false;
    }
  } else if constexpr (std::is_same_v<T, v8::Boolean>) {
    if (!value->IsBoolean()) {
      return false;
    }
  } else if constexpr (std::is_same_v<T, v8::Number>) {
    if (!value->IsNumber()) {
      return false;
    }
  }
  return v8::Local<T>::Cast(value);
}

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Object> target,
               const char* property) -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsObject()) {
    return false;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return false;
  }
  return CheckOrCastReadValue<T>(result);
}
template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Object> target,
               const char* property) -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsObject()) {
    return false;
  }

  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return false;
  }
  return CheckOrCastReadValue<T>(result);
}

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Function> target,
               const char* property) -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsFunction()) {
    return false;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return false;
  }

  return CheckOrCastReadValue<T>(result);
}
template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Function> target,
               const char* property) -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsFunction()) {
    return false;
  }

  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return false;
  }

  return CheckOrCastReadValue<T>(result);
}

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Value> value,
               const char* property) -> base::Result<v8::Local<T>, bool> {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }

  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T>(isolate, context, target, property);
}
template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Value> value,
               const char* property) -> base::Result<v8::Local<T>, bool> {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }

  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T>(isolate, context, target, property);
}

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue([[maybe_unused]] v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Object> target,
               const v8::Local<v8::Value> property)
    -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsObject()) {
    return false;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return false;
  }

  return CheckOrCastReadValue<T>(result);
}
template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Object> target,
               const v8::Local<v8::Value> property)
    -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsObject()) {
    return false;
  }

  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return false;
  }

  return CheckOrCastReadValue<T>(result);
}

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue([[maybe_unused]] v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Function> target,
               const v8::Local<v8::Value> property)
    -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsFunction()) {
    return false;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return false;
  }

  return CheckOrCastReadValue<T>(result);
}
template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Function> target,
               const v8::Local<v8::Value> property)
    -> base::Result<v8::Local<T>, bool> {
  if (target.IsEmpty() || !target->IsFunction()) {
    return false;
  }

  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return false;
  }

  return CheckOrCastReadValue<T>(result);
}

template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Value> value,
               const v8::Local<v8::Value> property)
    -> base::Result<v8::Local<T>, bool> {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }

  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T>(isolate, context, target, property);
}
template <typename T>
  requires(std::is_base_of_v<v8::Value, T>)
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Value> value,
               const v8::Local<v8::Value> property)
    -> base::Result<v8::Local<T>, bool> {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T>(isolate, context, target, property);
}

template <typename T, T default_value>
auto CastReadValue(v8::Isolate* isolate,
                   const v8::Local<v8::Context> context,
                   const v8::Local<v8::Value> value) -> T {
  if constexpr (std::is_same_v<T, std::string>) {
    return *v8::String::Utf8Value{isolate, value};
  } else if constexpr (std::is_same_v<T, bool>) {
    return value->BooleanValue(isolate);
  } else if constexpr (std::is_same_v<T, uint32_t>) {
    return value->Uint32Value(context).ToChecked();
  } else if constexpr (std::is_same_v<T, int>) {
    return value->Int32Value(context).ToChecked();
  } else if constexpr (std::is_same_v<T, int64_t>) {
    return value->IntegerValue(context).ToChecked();
  } else if constexpr (std::is_same_v<T, double>) {
    return value->NumberValue(context).ToChecked();
  }
  return default_value;
}
template <typename T, T default_value>
auto CastReadValue(ScriptState* script_state, const v8::Local<v8::Value> value)
    -> T {
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  if constexpr (std::is_same_v<T, std::string>) {
    return *v8::String::Utf8Value{isolate, value};
  } else if constexpr (std::is_same_v<T, bool>) {
    return value->BooleanValue(isolate);
  } else if constexpr (std::is_same_v<T, uint32_t>) {
    return value->Uint32Value(context).ToChecked();
  } else if constexpr (std::is_same_v<T, int>) {
    return value->Int32Value(context).ToChecked();
  } else if constexpr (std::is_same_v<T, int64_t>) {
    return value->IntegerValue(context).ToChecked();
  } else if constexpr (std::is_same_v<T, double>) {
    return value->NumberValue(context).ToChecked();
  }
  return default_value;
}

template <typename T, T default_value>
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Object> target,
               const char* property) -> T {
  if (target.IsEmpty() || !target->IsObject()) {
    return default_value;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}
template <typename T, T default_value>
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Object> target,
               const char* property) -> T {
  if (target.IsEmpty() || !target->IsObject()) {
    return default_value;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}

template <typename T, T default_value>
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Function> target,
               const char* property) -> T {
  if (target.IsEmpty() || !target->IsFunction()) {
    return default_value;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}
template <typename T, T default_value>
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Function> target,
               const char* property) -> T {
  if (target.IsEmpty() || !target->IsFunction()) {
    return default_value;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, V8String(isolate, property)).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}

template <typename T, T default_value>
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Value> value,
               const char* property) -> T {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }

  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T, default_value>(isolate, context, target, property);
}
template <typename T, T default_value>
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Value> value,
               const char* property) -> T {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T, default_value>(isolate, context, target, property);
}

template <typename T, T default_value>
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Object> target,
               const v8::Local<v8::Value> property) -> T {
  if (target.IsEmpty() || !target->IsObject()) {
    return default_value;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}
template <typename T, T default_value>
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Object> target,
               const v8::Local<v8::Value> property) -> T {
  if (target.IsEmpty() || !target->IsObject()) {
    return default_value;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return default_value;
  }
  return CastReadValue<T, default_value>(isolate, context, result);
}

template <typename T, T default_value>
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Function> target,
               const v8::Local<v8::Value> property) -> T {
  if (target.IsEmpty() || !target->IsFunction()) {
    return default_value;
  }

  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}
template <typename T, T default_value>
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Function> target,
               const v8::Local<v8::Value> property) -> T {
  if (target.IsEmpty() || !target->IsFunction()) {
    return default_value;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  v8::Local<v8::Value> result;
  if (!target->Get(context, property).ToLocal(&result)) {
    return default_value;
  }

  return CastReadValue<T, default_value>(isolate, context, result);
}

template <typename T, T default_value>
auto ReadValue(v8::Isolate* isolate,
               const v8::Local<v8::Context> context,
               const v8::Local<v8::Value> value,
               const v8::Local<v8::Value> property) -> T {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }
  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T, default_value>(isolate, context, target, property);
}
template <typename T, T default_value>
auto ReadValue(ScriptState* script_state,
               const v8::Local<v8::Value> value,
               const v8::Local<v8::Value> property) -> T {
  if (value.IsEmpty() || (!value->IsObject() && !value->IsFunction())) {
    return false;
  }
  v8::Isolate* isolate{script_state->GetIsolate()};
  v8::Local<v8::Context> context{script_state->GetContext()};
  const v8::Local target{value.As<v8::Object>()};
  return ReadValue<T, default_value>(isolate, context, target, property);
}

}  // namespace embd
