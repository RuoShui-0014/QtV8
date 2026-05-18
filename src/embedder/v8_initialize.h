#pragma once

#include <v8.h>

namespace embedder {

class V8Initialize {
 public:
  static v8::MaybeLocal<v8::Value> PrepareStackTraceCallback(
      v8::Local<v8::Context> context,
      v8::Local<v8::Value> error,
      v8::Local<v8::Array> sites);
  static size_t NearHeapLimitCallback(void* data,
                                      size_t current_heap_limit,
                                      size_t initial_heap_limit);
  static void InitializeIsolate(v8::Isolate* isolate);
};

}  // namespace embedder
