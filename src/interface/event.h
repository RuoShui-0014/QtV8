#pragma once

#include "embedder/script_state.h"
#include "embedder/script_wrappable.h"
#include "embedder/wrapper_type_info.h"

namespace qtv8 {

class V8Event;

class Event final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Event();
  ~Event() override;

  static Event* Create();

  bool GetIsTrusted() { return false; }

  std::unique_ptr<uint8_t> data_;

  void Trace(cppgc::Visitor* visitor) const override;
};

}  // namespace qtv8
