#include "embedder/v8_per_context_data.h"

namespace embedder {

V8PerContextData::V8PerContextData(const v8::Local<v8::Context>) {}
V8PerContextData::~V8PerContextData() {}

void V8PerContextData::Trace(cppgc::Visitor* visitor) const {}

void V8PerContextData::Dispose() {}

}  // namespace embedder
