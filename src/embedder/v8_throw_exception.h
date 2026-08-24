#pragma once

#include "base/config.h"
#include "embedder/emb_string.h"
#include "v8-forward.h"
#include "v8-isolate.h"
#include "v8-local-handle.h"

namespace embd {

// Provides utility functions to create and/or throw JS built-in errors.
class BASE_EXPORT V8ThrowException {
 public:
  static void ThrowException(v8::Isolate* isolate,
                             v8::Local<v8::Value> exception) {
    if (!isolate->IsExecutionTerminating()) {
      isolate->ThrowException(exception);
    }
  }

  static v8::Local<v8::Value> CreateError(v8::Isolate*,
                                          const embd::String& message);
  static v8::Local<v8::Value> CreateRangeError(v8::Isolate*,
                                               const embd::String& message);
  static v8::Local<v8::Value> CreateReferenceError(v8::Isolate*,
                                                   const embd::String& message);
  static v8::Local<v8::Value> CreateSyntaxError(v8::Isolate*,
                                                const embd::String& message);
  static v8::Local<v8::Value> CreateTypeError(v8::Isolate*,
                                              const embd::String& message);
  static v8::Local<v8::Value> CreateWasmCompileError(
      v8::Isolate*,
      const embd::String& message);
  static v8::Local<v8::Value> CreateWasmLinkError(v8::Isolate*,
                                                  const embd::String& message);
  static v8::Local<v8::Value> CreateWasmRuntimeError(
      v8::Isolate*,
      const embd::String& message);

  static void ThrowError(v8::Isolate*, const embd::String& message);
  static void ThrowRangeError(v8::Isolate*, const embd::String& message);
  static void ThrowReferenceError(v8::Isolate*, const embd::String& message);
  static void ThrowSyntaxError(v8::Isolate*, const embd::String& message);
  static void ThrowTypeError(v8::Isolate*, const embd::String& message);
  static void ThrowWasmCompileError(v8::Isolate*, const embd::String& message);
  static void ThrowWasmLinkError(v8::Isolate*, const embd::String& message);
  static void ThrowWasmRuntimeError(v8::Isolate*, const embd::String& message);
};

}  // namespace embd
