#include "embedder/dictionary_base.h"

#include "embedder/script_state.h"
#include "embedder/v8_per_isolate_data.h"

namespace embd {

v8::Local<v8::Value> DictionaryBase::ToV8(ScriptState* script_state) const {
  const void* const key{TemplateKey()};
  auto* per_isolate_data{V8PerIsolateData::From(script_state->GetIsolate())};
  v8::MaybeLocal<v8::DictionaryTemplate> maybe_template{
      per_isolate_data->FindV8DictionaryTemplate(key)};
  v8::Local<v8::DictionaryTemplate> just_template;
  if (!maybe_template.IsEmpty()) {
    just_template = maybe_template.ToLocalChecked();
  } else {
    std::vector<std::string_view> properties;
    FillTemplateProperties(properties);
    just_template = v8::DictionaryTemplate::New(
        script_state->GetIsolate(), v8::MemorySpan<const std::string_view>(
                                        properties.data(), properties.size()));
    per_isolate_data->AddV8DictionaryTemplate(key, just_template);
  }
  return FillValues(script_state, just_template).As<v8::Value>();
}

}  // namespace embd
