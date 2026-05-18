#pragma once

#include "src/embedder/script_wrappable.h"
#include "src/embedder/wrapper_type_info.h"

namespace qtv8 {

class V8Event;

class Event final : public embedder::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Event();
  ~Event() override;

  std::unique_ptr<uint8_t> data_;

  void Trace(cppgc::Visitor* visitor) const override;
};

}  // namespace qtv8
