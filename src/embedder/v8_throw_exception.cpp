#include "embedder/v8_throw_exception.h"

#include "embedder/v8_binding.h"
#include "v8-exception.h"

namespace embd {

#define DEFINE_CREATE_AND_THROW_ERROR_FUNC(blinkErrorType, v8ErrorType,        \
                                           defaultMessage)                     \
  v8::Local<v8::Value> V8ThrowException::Create##blinkErrorType(               \
      v8::Isolate* isolate, const embd::String& message) {                     \
    return v8::Exception::v8ErrorType(                                         \
        embd::V8String(isolate, message.IsNull() ? defaultMessage : message)); \
  }                                                                            \
                                                                               \
  void V8ThrowException::Throw##blinkErrorType(v8::Isolate* isolate,           \
                                               const embd::String& message) {  \
    ThrowException(isolate, Create##blinkErrorType(isolate, message));         \
  }

DEFINE_CREATE_AND_THROW_ERROR_FUNC(Error, Error, "Error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(RangeError, RangeError, "Range error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(ReferenceError,
                                   ReferenceError,
                                   "Reference error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(SyntaxError, SyntaxError, "Syntax error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(TypeError, TypeError, "Type error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(WasmCompileError,
                                   WasmCompileError,
                                   "Compile error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(WasmLinkError, WasmLinkError, "Link error")
DEFINE_CREATE_AND_THROW_ERROR_FUNC(WasmRuntimeError,
                                   WasmRuntimeError,
                                   "Runtime error")

#undef DEFINE_CREATE_AND_THROW_ERROR_FUNC

}  // namespace embd
