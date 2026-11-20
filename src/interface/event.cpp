#include "interface/event.h"

#include "spdlog/spdlog.h"
#include "v8_embedded/script_wrappable.h"


namespace qtv8 {

Event::Event() {
  SPDLOG_TRACE("Event::Event");
}

Event::~Event() {
  SPDLOG_TRACE("Event::~Event");
}

Event* Event::Create() {
  return embd::MakeThreadCppgcObject<Event>();
}

void Event::Trace(cppgc::Visitor* visitor) const {
  SPDLOG_TRACE("Event::Trace");
  embd::ScriptWrappable::Trace(visitor);
}

}  // namespace qtv8
