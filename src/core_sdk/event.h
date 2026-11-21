#pragma once

#include "v8_embedded/script_wrappable.h"
#include "v8_embedded/wrapper_type_info.h"

namespace qtv8 {

class Event final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Event();
  ~Event() override;

  static Event* Create();

  bool GetIsTrusted() { return false; }

  void Trace(cppgc::Visitor* visitor) const override;
};

}  // namespace qtv8
