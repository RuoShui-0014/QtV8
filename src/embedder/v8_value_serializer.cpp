#include "v8_value_serializer.h"

#include "v8-value-serializer.h"

#ifdef ENABLE_MINIMALLOC
#include "mimalloc.h"
#endif

namespace embd {

V8ValueSerializer::V8ValueSerializer(v8::Isolate* isolate)
    : v8::ValueSerializer{isolate, this}, isolate_{isolate} {}

V8ValueSerializer::~V8ValueSerializer() {}

void V8ValueSerializer::ThrowDataCloneError(v8::Local<v8::String> message) {}

void* V8ValueSerializer::ReallocateBufferMemory(void* old_buffer,
                                                size_t size,
                                                size_t* actual_size) {
  void* buffer{nullptr};
  // 首次申请内存
#ifdef ENABLE_MINIMALLOC
  if (old_buffer == nullptr) {
    buffer = mi_malloc(size);
  } else {
    buffer = mi_realloc(old_buffer, size);
  }
#else
  if (old_buffer == nullptr) {
    buffer = malloc(size);
  } else {
    buffer = realloc(old_buffer, size);
  }
#endif
  *actual_size = buffer ? size : 0;
  return buffer;
}

void V8ValueSerializer::FreeBufferMemory(void* buffer) {
#ifdef ENABLE_MINIMALLOC
  mi_free(buffer);
#else
  free(buffer);
#endif
}

void V8ValueSerializer::FreeMemory(void* buffer) {
#ifdef ENABLE_MINIMALLOC
  mi_free(buffer);
#else
  free(buffer);
#endif
}

}  // namespace embd
