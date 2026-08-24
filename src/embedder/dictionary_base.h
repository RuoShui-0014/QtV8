#pragma once

#include "base/config.h"
#include "v8-cppgc.h"
#include "v8-forward.h"
#include "v8-local-handle.h"

namespace embd {

class ScriptState;

class BASE_EXPORT InputDictionaryBase
    : public cppgc::GarbageCollected<InputDictionaryBase> {
 public:
  InputDictionaryBase(const InputDictionaryBase&) = delete;
  InputDictionaryBase(const InputDictionaryBase&&) = delete;
  InputDictionaryBase& operator=(const InputDictionaryBase&) = delete;
  InputDictionaryBase& operator=(const InputDictionaryBase&&) = delete;

  virtual ~InputDictionaryBase() = default;
  virtual void Trace(cppgc::Visitor*) const {}

 protected:
  InputDictionaryBase() = default;
};

// A dictionary that supports conversion from from and to script value.
// See InputDictionaryBase for additional context.
class BASE_EXPORT DictionaryBase : public InputDictionaryBase {
 public:
  ~DictionaryBase() override = default;

  v8::Local<v8::Value> ToV8(ScriptState* script_state) const;

 protected:
  DictionaryBase() = default;

  virtual const void* TemplateKey() const = 0;
  virtual void FillTemplateProperties(
      std::vector<std::string_view>& properties) const = 0;
  virtual v8::Local<v8::Object> FillValues(
      ScriptState* script_state,
      v8::Local<v8::DictionaryTemplate> dict_template) const = 0;
};

}  // namespace embd
