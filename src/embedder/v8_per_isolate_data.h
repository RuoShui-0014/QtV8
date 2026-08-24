#pragma once

#include <v8.h>

#include "base/config.h"
#include "base/hash_map.h"
#include "base/ref_counter.h"
#include "run_loop/task_runner.h"
#include "v8-platform.h"

namespace embd {

struct WrapperTypeInfo;

enum IsolateDataIndex : uint32_t {
  kV8PerIsolateData = 0,
  kV8CustomData = 1,
};

class BASE_EXPORT V8PerIsolateData final {
  using V8TemplateMap =
      base::NodeHashMap<const void*, v8::Eternal<v8::Template>>;
  using V8DictTemplateMap =
      base::NodeHashMap<const void*, v8::Eternal<v8::DictionaryTemplate>>;

  v8::Isolate* isolate_{};
  std::array<std::shared_ptr<v8::TaskRunner>, 3> v8_task_runners_;
  base::RefCounter<uv::TaskRunner> uv_task_runner_;
  V8TemplateMap v8_template_map_;
  V8DictTemplateMap v8_dict_template_map_;

 public:
  V8PerIsolateData(
      v8::Isolate* isolate,
      const std::shared_ptr<v8::TaskRunner>& v8_best_effort_task_runner,
      const std::shared_ptr<v8::TaskRunner>& v8_user_visible_task_runner,
      const std::shared_ptr<v8::TaskRunner>& v8_user_blocking_task_runner,
      const base::RefCounter<uv::TaskRunner>& uv_task_runner = {});
  ~V8PerIsolateData();

  static V8PerIsolateData* From(v8::Isolate* isolate);

  v8::Isolate* GetIsolate() const { return isolate_; }

  std::shared_ptr<v8::TaskRunner> GetV8TaskRunner(
      v8::TaskPriority priority) const;
  base::RefCounter<uv::TaskRunner> GetUVTaskRunner() const {
    return uv_task_runner_;
  }

  v8::Local<v8::Template> FindV8Template(const void* key);
  void AddV8Template(const void* key, v8::Local<v8::Template> value);

  v8::Local<v8::DictionaryTemplate> FindV8DictionaryTemplate(const void* key);
  void AddV8DictionaryTemplate(const void* key,
                               v8::Local<v8::DictionaryTemplate> value);

  bool HasInstance(const WrapperTypeInfo* wrapper_type_info,
                   v8::Local<v8::Value> target);
};

}  // namespace embd
