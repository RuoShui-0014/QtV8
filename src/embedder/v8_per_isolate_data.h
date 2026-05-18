#pragma once

#include <v8.h>

#include "absl/container/flat_hash_map.h"

namespace embedder {

class WrapperTypeInfo;

enum IsolateDataIndex : uint32_t {
  kV8PerIsolateData = 0,
};

class V8PerIsolateData final {
  using V8TemplateMap =
      absl::flat_hash_map<const void*, v8::Eternal<v8::Template>>;

  v8::Isolate* isolate_{nullptr};
  std::shared_ptr<v8::TaskRunner> task_runner_;
  V8TemplateMap template_map_;

 public:
  explicit V8PerIsolateData(v8::Isolate* isolate,
                            const std::shared_ptr<v8::TaskRunner>& task_runner);
  ~V8PerIsolateData();

  static V8PerIsolateData* From(v8::Isolate* isolate);

  v8::Isolate* GetIsolate() const { return isolate_; }
  std::shared_ptr<v8::TaskRunner> GetTaskRunner() const { return task_runner_; }

  v8::Local<v8::Template> FindV8Template(const void* key);
  void AddV8Template(const void* key, v8::Local<v8::Template> value);

  bool HasInstance(const WrapperTypeInfo* wrapper_type_info,
                   v8::Local<v8::Value> target);
};

}  // namespace embedder
