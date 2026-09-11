#include "embedder/union_base.h"

#include "embedder/exception_messages.h"
#include "embedder/exception_state.h"

namespace embd {

// static
void UnionBase::ThrowTypeErrorNotOfType(ExceptionState& exception_state,
                                        const char* expected_type) {
  exception_state.ThrowTypeError(
      ExceptionMessages::ValueNotOfType(expected_type));
}

}  // namespace embd
