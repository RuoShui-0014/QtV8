#pragma once

#include <cstddef>
#include <cstdint>

#include "embedder/emb_string.h"
#include "embedder/script_value.h"

namespace embd {

struct JSUndefined {};

struct JSNull {
  using type = std::nullptr_t;
};

struct JSBoolean {
  using type = bool;
};

struct JSString {
  using type = String;
};

struct JSObject {};

struct JSFunction {};

template <typename T>
struct JSArray {
  using type = String;
};

struct JSAny {
  using type = ScriptValue;
};
struct JSSymbol {};
struct JSNumber {
  using type = double;
};
struct JSDouble : public JSNumber {
  using type = double;
};
struct JSInt16 : public JSNumber {
  using type = int32_t;
};
struct JSUint16 : public JSNumber {
  using type = uint32_t;
};
struct JSInt32 : public JSNumber {
  using type = int32_t;
};
struct JSUint32 : public JSNumber {
  using type = uint32_t;
};
struct JSInt64 : public JSNumber {
  using type = int64_t;
};
struct JSUint64 : public JSNumber {
  using type = uint64_t;
};

}  // namespace embd
