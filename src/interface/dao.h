#pragma once

#include <cppgc/persistent.h>

#include <string>
#include <string_view>

#include "src/embedder/script_wrappable.h"
#include "src/embedder/wrapper_type_info.h"

namespace qtv8 {

class Event;

class Dao final : public embedder::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Dao();
  ~Dao() override;

  Dao* GetDao() { return this; }
  Event* GetEvent();

  std::string Test(std::string, std::string, std::string, std::string) {
    return "";
  }

  // atob: base64 decode, btoa: base64 encode
  std::string Atob(std::string_view src) const;
  std::string Btoa(std::string_view src) const;

  void Trace(cppgc::Visitor* visitor) const override;

  cppgc::Member<Event> event_;

  // private:
  int num{0};
};

}  // namespace qtv8
