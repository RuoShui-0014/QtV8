#pragma once

#include <v8.h>

#include <cstdint>
#include <format>
#include <utility>
#include <vector>

#include "embedder/callback_function_base.h"
#include "embedder/dictionary_base.h"
#include "embedder/emb_string.h"
#include "embedder/js_type.h"
#include "embedder/script_value.h"
#include "embedder/script_wrappable.h"
#include "embedder/union_base.h"
#include "embedder/v8_per_isolate_data.h"
#include "embedder/v8_throw_exception.h"

namespace embd {

template <typename T, typename SFINAEHelper = void>
struct ArgItem;

template <typename T>
concept ObjectValueType = std::derived_from<T, embd::ScriptWrappable> ||
                          std::derived_from<T, embd::CallbackFunctionBase> ||
                          std::derived_from<T, embd::DictionaryBase>;

// IDL 联合类型(生成代码里的 V8Union{A}Or{B}, 都派生自 embd::UnionBase)自带
// Web IDL 联合类型转换算法的谓词: 生成类提供静态 Check()。声明为 concept 以便
// 与下面的对象类型重载区分(union 既不派生自 ScriptWrappable 也不派生自
// DictionaryBase / CallbackFunctionBase)。
template <typename T>
concept UnionValueType = std::derived_from<T, embd::UnionBase>;

template <ObjectValueType T>
struct ArgItem<T> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    if constexpr (std::derived_from<T, embd::ScriptWrappable>) {
      return !value.IsEmpty() && value->IsObject() &&
             V8PerIsolateData::From(isolate)->HasInstance(
                 T::GetStaticWrapperTypeInfo(), value);
    } else if constexpr (std::derived_from<T, embd::CallbackFunctionBase>) {
      return !value.IsEmpty() &&
             ((value->IsObject() && value.As<v8::Object>()->IsCallable()) ||
              value->IsFunction());
    } else if constexpr (std::derived_from<T, embd::DictionaryBase>) {
      return !value.IsEmpty() && value->IsObject();
    }
  }
  static embd::String Error(size_t i) {
    if constexpr (std::derived_from<T, embd::ScriptWrappable>) {
      return std::format(
          "Arg{} must be an object and binding script wrappable.", i);
    } else if constexpr (std::derived_from<T, embd::CallbackFunctionBase>) {
      return std::format("Arg{} must be an object and callback function.", i);
    } else if constexpr (std::derived_from<T, embd::DictionaryBase>) {
      return std::format("Arg{} must be an object.", i);
    }
  }
};

// 联合类型参数: 由生成的 union 类按 Web IDL 联合类型转换算法判定
// (Check() 与 Create() 使用同一套谓词, 检查通过后 V8GetArgValue 必然能转换)。
template <UnionValueType T>
struct ArgItem<T> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && T::Check(isolate, value);
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be of type {}.", i, T::UnionNameInIDL());
  }
};

// any
template <>
struct ArgItem<JSAny> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return true;
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be any value.", i);
  }
};
template <>
struct ArgItem<v8::Value> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsValue();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be any value.", i);
  }
};
template <>
struct ArgItem<embd::ScriptValue> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && true;
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be any value.", i);
  }
};

// array
template <typename T>
struct ArgItem<JSArray<T>> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsArray();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be array.", i);
  }
};
template <>
struct ArgItem<v8::Array> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsArray();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be array.", i);
  }
};
template <typename T>
struct ArgItem<std::vector<T>> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsArray();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be array.", i);
  }
};

// object
template <>
struct ArgItem<JSObject> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsObject();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be object.", i);
  }
};
template <>
struct ArgItem<v8::Object> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsObject();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be object.", i);
  }
};

// function
template <>
struct ArgItem<JSFunction> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() &&
           ((value->IsObject() && value.As<v8::Object>()->IsCallable()) ||
            value->IsFunction());
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be function.", i);
  }
};
template <>
struct ArgItem<v8::Function> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() &&
           ((value->IsObject() && value.As<v8::Object>()->IsCallable()) ||
            value->IsFunction());
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be function.", i);
  }
};

// string
template <>
struct ArgItem<JSString> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsString();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be string.", i);
  }
};
template <>
struct ArgItem<v8::String> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsString();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be string.", i);
  }
};
template <>
struct ArgItem<embd::String> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsString();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be string.", i);
  }
};

template <>
struct ArgItem<v8::Name> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsName();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be string or symbol.", i);
  }
};

// symbol
template <>
struct ArgItem<JSSymbol> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsSymbol();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be symbol.", i);
  }
};
template <>
struct ArgItem<v8::Symbol> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsSymbol();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be symbol.", i);
  }
};

// boolean
template <>
struct ArgItem<JSBoolean> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsBoolean();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be boolean.", i);
  }
};
template <>
struct ArgItem<v8::Boolean> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsBoolean();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be boolean.", i);
  }
};
template <>
struct ArgItem<bool> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsBoolean();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be boolean.", i);
  }
};

// null
template <>
struct ArgItem<JSNull> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsNull();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be null.", i);
  }
};
template <>
struct ArgItem<std::nullptr_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsNull();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be null.", i);
  }
};

// undefined
template <>
struct ArgItem<JSUndefined> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUndefined();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be undefined.", i);
  }
};

// number
template <>
struct ArgItem<JSNumber> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsNumber();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be number.", i);
  }
};
template <>
struct ArgItem<v8::Number> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsNumber();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be number.", i);
  }
};

// double
template <>
struct ArgItem<JSDouble> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsNumber();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be double.", i);
  }
};
template <>
struct ArgItem<double> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsNumber();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be double.", i);
  }
};

// int16
template <>
struct ArgItem<JSInt16> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsInt32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int16 number.", i);
  }
};
template <>
struct ArgItem<int16_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsInt32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int16 number.", i);
  }
};

// uint16
template <>
struct ArgItem<JSUint16> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint16 number.", i);
  }
};
template <>
struct ArgItem<uint16_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint16 number.", i);
  }
};

// int32
template <>
struct ArgItem<JSInt32> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsInt32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int32 number.", i);
  }
};
template <>
struct ArgItem<v8::Int32> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsInt32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int32 number.", i);
  }
};
template <>
struct ArgItem<int32_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsInt32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int32 number.", i);
  }
};

// uint32
template <>
struct ArgItem<JSUint32> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint32 number.", i);
  }
};
template <>
struct ArgItem<v8::Uint32> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint32 number.", i);
  }
};
template <>
struct ArgItem<uint32_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint32 number.", i);
  }
};

// int64
template <>
struct ArgItem<JSInt64> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsBigInt();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int64 number.", i);
  }
};
template <>
struct ArgItem<int64_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsInt32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be int64 number.", i);
  }
};

// uint64
template <>
struct ArgItem<JSUint64> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint64 number.", i);
  }
};
template <>
struct ArgItem<uint64_t> {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    return !value.IsEmpty() && value->IsUint32();
  }
  static embd::String Error(size_t i) {
    return std::format("Arg{} must be uint64 number.", i);
  }
};

// 可空类型参数('?', 如 DOMString? / Foo?)的检查项: JS null/undefined 也合法,
// 其余情况与 ArgItem<T> 相同。null/undefined 随后由 V8GetArgValue<T> 转成 T
// 的"空值"(embd::String 的 Null 态 / 指针 nullptr / 字典为 nullptr)。
// 仅对 C++ 边界能表达 null 的类型(string? 与对象/接口/字典类型)使用
// (由 idl / json 生成器按类型判定, 见两个 type_map.py)。
template <typename T>
struct NullableArgItem {
  static bool Check(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
    if (value.IsEmpty()) {
      return false;
    }
    return value->IsNullOrUndefined() || ArgItem<T>::Check(isolate, value);
  }
  static embd::String Error(size_t i) { return ArgItem<T>::Error(i); }
};

template <typename Item>
bool CheckArg(v8::Isolate* isolate, const v8::Local<v8::Value>& value) {
  if (!Item::Check(isolate, value)) [[unlikely]] {
    return false;
  }
  return true;
}

template <size_t I, typename Item>
bool CheckRequireArg(const v8::FunctionCallbackInfo<v8::Value>& info) {
  v8::Isolate* isolate{info.GetIsolate()};
  if (info.Length() <= static_cast<int>(I)) [[unlikely]] {
    embd::V8ThrowException::ThrowTypeError(isolate,
                                           "Missing required argument.");
    return false;
  }
  if (!CheckArg<Item>(isolate, info[I])) [[unlikely]] {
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
  if (info.Length() <= static_cast<int>(I) ||
      !CheckArg<Item>(info.GetIsolate(), info[I])) {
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
