#pragma once

#include <v8.h>

#include "cppgc/garbage-collected.h"
#include "cppgc/member.h"

namespace embd {

class ScriptState;

class V8PerContextData final
    : public cppgc::GarbageCollected<V8PerContextData> {
 public:
  explicit V8PerContextData(v8::Local<v8::Context> context);
  ~V8PerContextData();

  V8PerContextData(const V8PerContextData&) = delete;
  V8PerContextData& operator=(const V8PerContextData&) = delete;

  void Dispose();

  void Trace(cppgc::Visitor* visitor) const;
};

}  // namespace embd
