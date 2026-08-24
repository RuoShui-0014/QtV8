#include "embedder/v8_per_context_data.h"

#include "cppgc/visitor.h"
#include "embedder/script_state.h"
#include "embedder/script_wrappable.h"

namespace embd {

V8PerContextData::V8PerContextData(const v8::Local<v8::Context> context) {}

V8PerContextData::~V8PerContextData() {}

void V8PerContextData::Trace(cppgc::Visitor* visitor) const {}

void V8PerContextData::Dispose() {}

}  // namespace embd
