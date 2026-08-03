#pragma once

#include <v8.h>

#include <cstdint>
#include <format>
#include <type_traits>
#include <utility>

#include "embedder/exception_messages.h"
#include "embedder/script_wrappable.h"
#include "embedder/v8_throw_exception.h"

namespace embd {

template <typename T>
struct ArgItem;

template <typename V8T>
struct ArgItem {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsObject() && V8T::ToWrappable(isolate, value);
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be an object and binding script wrappable.",
                       i);
  }
};
template <>
struct ArgItem<v8::Value> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsValue();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be any value.", i);
  }
};
template <>
struct ArgItem<v8::Object> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsObject();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be object.", i);
  }
};
template <>
struct ArgItem<v8::Function> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsObject();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be function.", i);
  }
};
template <>
struct ArgItem<v8::Array> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsArray();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be array.", i);
  }
};

template <>
struct ArgItem<v8::String> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsString();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be string.", i);
  }
};
template <>
struct ArgItem<embd::String> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsString();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be string.", i);
  }
};

template <>
struct ArgItem<v8::Name> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsName();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be string or symbol.", i);
  }
};

template <>
struct ArgItem<v8::Symbol> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsName();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be symbol.", i);
  }
};

template <>
struct ArgItem<v8::Boolean> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsBoolean();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be boolean.", i);
  }
};
template <>
struct ArgItem<bool> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsBoolean();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be boolean.", i);
  }
};

template <>
struct ArgItem<v8::Number> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsNumber();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be number.", i);
  }
};
template <>
struct ArgItem<double> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsNumber();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be number.", i);
  }
};

template <>
struct ArgItem<v8::Int32> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsInt32();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be int32 number.", i);
  }
};
template <>
struct ArgItem<int32_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsInt32();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be int32 number.", i);
  }
};

template <>
struct ArgItem<v8::Uint32> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsUint32();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be uint32 number.", i);
  }
};
template <>
struct ArgItem<uint32_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsUint32();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be uint32 number.", i);
  }
};

template <>
struct ArgItem<v8::BigInt> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return value->IsBigInt();
  }
  static std::string Error(size_t i) {
    return std::format("Arg{} must be bigint number.", i);
  }
};

template <size_t I, typename Item>
bool CheckRequireArg(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate{info.GetIsolate()};
  if (info.Length() <= static_cast<int>(I)) [[unlikely]] {
    embd::V8ThrowException::ThrowTypeError(isolate,
                                           "Missing required argument.");
    return false;
  }
  if (!Item::Check(isolate, info[I])) [[unlikely]] {
    embd::V8ThrowException::ThrowTypeError(isolate, Item::Error(I).data());
    return false;
  }
  return true;
}

template <typename... Items, size_t... I>
bool CheckRequireArgsImpl(const v8::FunctionCallbackInfo<v8::Value>& info,
                          std::index_sequence<I...>) {
  return (... && CheckRequireArg<I, Items>(info));
}

template <typename... Items>
bool CheckRequireArgs(const v8::FunctionCallbackInfo<v8::Value>& info) {
  return CheckRequireArgsImpl<Items...>(info,
                                        std::index_sequence_for<Items...>{});
}

template <size_t I, typename Item>
bool CheckOptionArg(const v8::FunctionCallbackInfo<v8::Value>& info) {
  if (info.Length() <= static_cast<int>(I) || !Item::Check(info[I])) {
    return false;
  }
  return true;
}
template <typename... Items, size_t... I>
bool CheckOptionArgsImpl(const v8::FunctionCallbackInfo<v8::Value>& info,
                         std::index_sequence<I...>) {
  return (... && CheckOptionArg<I, Items>(info));
}

template <typename... Items>
bool CheckOptionArgs(const v8::FunctionCallbackInfo<v8::Value>& info) {
  return CheckOptionArgsImpl<Items...>(info,
                                       std::index_sequence_for<Items...>{});
}

}  // namespace embd
