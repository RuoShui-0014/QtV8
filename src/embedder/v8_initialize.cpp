#include "embedder/v8_initialize.h"

#include <iostream>

namespace embd {

void V8Initialize::FatalErrorCallback(const char* location,
                                      const char* message) {
  std::cerr << "========== V8 FATAL ERROR ==========" << std::endl;

  if (location) {
    std::cerr << "Location: " << location << std::endl;
  }

  if (message) {
    std::cerr << "Message: " << message << std::endl;
  }

  std::cerr << "This is a fatal error. The application may crash." << std::endl;
  std::cerr << "====================================" << std::endl;
}

v8::MaybeLocal<v8::Value> V8Initialize::PrepareStackTraceCallback(
    const v8::Local<v8::Context> context,
    const v8::Local<v8::Value> error,
    const v8::Local<v8::Array> sites) {
  return error;
}

size_t V8Initialize::NearHeapLimitCallback(void* data,
                                           size_t current_heap_limit,
                                           size_t initial_heap_limit) {
  const double usage_percent{static_cast<double>(current_heap_limit) /
                             initial_heap_limit * 100};
  if (usage_percent >= 80) {
    v8::Isolate* isolate{static_cast<v8::Isolate*>(data)};
    v8::HeapStatistics stats;
    isolate->GetHeapStatistics(&stats);
    isolate->MemoryPressureNotification(v8::MemoryPressureLevel::kCritical);
  }

  return initial_heap_limit;
}

void V8Initialize::InitializeIsolate(v8::Isolate* isolate) {
  isolate->SetFatalErrorHandler(V8Initialize::FatalErrorCallback);
  // isolate->SetPrepareStackTraceCallback(
  //     V8Initialize::PrepareStackTraceCallback);
  isolate->AddNearHeapLimitCallback(V8Initialize::NearHeapLimitCallback,
                                    isolate);
}

}  // namespace embd
