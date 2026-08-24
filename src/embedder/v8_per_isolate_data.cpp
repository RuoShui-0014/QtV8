#include "embedder/v8_per_isolate_data.h"

#include <cstdint>

#include "base/check.h"
#include "embedder/wrapper_type_info.h"

namespace embd {

V8PerIsolateData::V8PerIsolateData(
    v8::Isolate* isolate,
    const std::shared_ptr<v8::TaskRunner>& v8_best_effort_task_runner,
    const std::shared_ptr<v8::TaskRunner>& v8_user_visible_task_runner,
    const std::shared_ptr<v8::TaskRunner>& v8_user_blocking_task_runner,
    const base::RefCounter<uv::TaskRunner>& uv_task_runner)
    : isolate_{isolate},
      v8_task_runners_{v8_best_effort_task_runner, v8_user_visible_task_runner,
                       v8_user_blocking_task_runner},
      uv_task_runner_{uv_task_runner} {
  isolate_->SetData(kV8PerIsolateData, this);
}

V8PerIsolateData::~V8PerIsolateData() {
  isolate_->SetData(kV8PerIsolateData, nullptr);
}

V8PerIsolateData* V8PerIsolateData::From(v8::Isolate* isolate) {
  return static_cast<V8PerIsolateData*>(isolate->GetData(kV8PerIsolateData));
}

std::shared_ptr<v8::TaskRunner> V8PerIsolateData::GetV8TaskRunner(
    v8::TaskPriority priority) const {
  return v8_task_runners_[static_cast<uint8_t>(priority)];
}

v8::Local<v8::Template> V8PerIsolateData::FindV8Template(const void* key) {
  if (const auto result{v8_template_map_.find(key)};
      result != v8_template_map_.end()) {
    return result->second.Get(isolate_);
  }
  return {};
}
void V8PerIsolateData::AddV8Template(const void* key,
                                     const v8::Local<v8::Template> value) {
  v8_template_map_.emplace(key, v8::Eternal<v8::Template>{isolate_, value});
}

v8::Local<v8::DictionaryTemplate> V8PerIsolateData::FindV8DictionaryTemplate(
    const void* key) {
  if (const auto result{v8_dict_template_map_.find(key)};
      result != v8_dict_template_map_.end()) {
    return result->second.Get(isolate_);
  }
  return {};
}
void V8PerIsolateData::AddV8DictionaryTemplate(
    const void* key,
    v8::Local<v8::DictionaryTemplate> value) {
  v8_dict_template_map_.emplace(
      key, v8::Eternal<v8::DictionaryTemplate>{isolate_, value});
}

bool V8PerIsolateData::HasInstance(const WrapperTypeInfo* wrapper_type_info,
                                   const v8::Local<v8::Value> target) {
  const auto result = v8_template_map_.find(wrapper_type_info);
  if (result == v8_template_map_.end()) {
    return false;
  }
  const v8::Local interface_template{result->second.Get(GetIsolate())};
  BT_DCHECK(interface_template->IsFunctionTemplate());
  return interface_template.As<v8::FunctionTemplate>()->HasInstance(target);
}

}  // namespace embd
