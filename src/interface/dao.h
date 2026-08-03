#pragma once

#include <cppgc/persistent.h>

#include <string>
#include <string_view>

#include "embedder/script_wrappable.h"
#include "embedder/wrapper_type_info.h"

namespace qtv8 {

class Event;

class Dao final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Dao();
  ~Dao() override;

  Dao* GetDao() { return this; }
  Event* GetEvent();

  std::string Test(const std::string&,
                   const std::string&,
                   const std::string&,
                   const std::string&) {
    return "";
  }

  // atob: base64 decode, btoa: base64 encode
  std::string Atob(const std::string& src) const;
  std::string Btoa(const std::string& src) const;

  void Trace(cppgc::Visitor* visitor) const override;

  cppgc::Member<Event> event_;

  // private:
  int num{0};
};

}  // namespace qtv8
