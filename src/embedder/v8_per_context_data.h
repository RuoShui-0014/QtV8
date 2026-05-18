#pragma once

#include <cppgc/garbage-collected.h>
#include <v8.h>

namespace embedder {

class V8PerContextData final
    : public cppgc::GarbageCollected<V8PerContextData> {
 public:
  explicit V8PerContextData(v8::Local<v8::Context>);
  ~V8PerContextData();

  V8PerContextData(const V8PerContextData&) = delete;
  V8PerContextData& operator=(const V8PerContextData&) = delete;

  void Dispose();

  void Trace(cppgc::Visitor* visitor) const;
};

}  // namespace embedder
