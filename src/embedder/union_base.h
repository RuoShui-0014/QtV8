#pragma once

#include <v8-cppgc.h>
#include <v8.h>

#include "base/config.h"
#include "cppgc/garbage-collected.h"

namespace embd {

class ExceptionState;

class BASE_EXPORT UnionBase : public cppgc::GarbageCollected<UnionBase> {
 public:
  virtual ~UnionBase() = default;

  virtual void Trace(cppgc::Visitor*) const {}

 protected:
  // Helper function to reduce the binary size of the generated bindings.
  static void ThrowTypeErrorNotOfType(ExceptionState& exception_state,
                                      const char* expected_type);

  UnionBase() = default;
};

}  // namespace embd
