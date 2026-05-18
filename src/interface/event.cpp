#include "interface/event.h"

#include "src/base/check.h"

#ifdef DEBUG
#include <iostream>
#endif

namespace qtv8 {

Event::Event() {
  DCODE({ std::cout << "Event::Event\n"; });
  data_ = std::make_unique<uint8_t>(1024 * 5);
}

Event::~Event() {
  DCODE({ std::cout << "Event::~Event\n"; });
}

void Event::Trace(cppgc::Visitor* visitor) const {
  DCODE({ std::cout << "Event::Trace\n"; });
  ScriptWrappable::Trace(visitor);
}

}  // namespace qtv8
