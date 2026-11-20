#pragma once

#include <cppgc/persistent.h>

#include "v8_embedded/embd_string.h"
#include "v8_embedded/exception_state.h"
#include "v8_embedded/script_value.h"
#include "v8_embedded/script_wrappable.h"
#include "v8_embedded/wrapper_type_info.h"

namespace qtv8 {

class Event;
class TimerCallback;

class Dao final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

 public:
  Dao();
  ~Dao() override;

  static Dao* Create();

  Dao* GetDao() { return this; }

  embd::String Atob(embd::ExceptionState& excpetion_state,
                    const embd::String& str);
  embd::String Btoa(embd::ExceptionState& excpetion_state,
                    const embd::String& str);

  int64_t SetTimeout(embd::ScriptState* script_state,
                     TimerCallback* handler,
                     uint64_t timeout = 0,
                     const std::vector<embd::ScriptValue>& args =
                         std::vector<embd::ScriptValue>());
  void ClearTimeout(embd::ScriptState* script_state, int64_t id = 0);
  int64_t SetInterval(embd::ScriptState* script_state,
                      TimerCallback* handler,
                      uint64_t interval = 0,
                      const std::vector<embd::ScriptValue>& args =
                          std::vector<embd::ScriptValue>());
  void ClearInterval(embd::ScriptState* script_state, int64_t id = 0);

  void Trace(cppgc::Visitor* visitor) const override;

 private:
};

}  // namespace qtv8
