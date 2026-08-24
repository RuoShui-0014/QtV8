#pragma once

#include "v8-value-serializer.h"

namespace embd {

class V8ValueSerializer : public v8::ValueSerializer::Delegate,
                          public v8::ValueSerializer {
 public:
  V8ValueSerializer(v8::Isolate* isolate = nullptr);
  ~V8ValueSerializer() override;

  void ThrowDataCloneError(v8::Local<v8::String> message) override;

  void* ReallocateBufferMemory(void* old_buffer,
                               size_t size,
                               size_t* actual_size) override;

  void FreeBufferMemory(void* buffer) override;

  static void FreeMemory(void* buffer);

 private:
  v8::Isolate* isolate_{};
};

}  // namespace embd
