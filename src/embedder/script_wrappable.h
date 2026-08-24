#pragma once

#include <v8.h>

#include "base/config.h"
#include "cppgc/allocation.h"
#include "cppgc/garbage-collected.h"
#include "embedder/script_state.h"
#include "embedder/thread_state.h"
#include "embedder/wrapper_type_info.h"
#include "v8-cppgc.h"
#include "v8-traced-handle.h"

namespace embd {

#define DEFINE_WRAPPERTYPEINFO()                                     \
 public:                                                             \
  const embd::WrapperTypeInfo* GetWrapperTypeInfo() const override { \
    return &wrapper_type_info_;                                      \
  }                                                                  \
  static const embd::WrapperTypeInfo* GetStaticWrapperTypeInfo() {   \
    return &wrapper_type_info_;                                      \
  }                                                                  \
                                                                     \
 private:                                                            \
  static const embd::WrapperTypeInfo& wrapper_type_info_;

class BASE_EXPORT ScriptWrappable
    : public cppgc::GarbageCollected<ScriptWrappable>,
      public cppgc::NameProvider {
 public:
  virtual ~ScriptWrappable();

  ScriptWrappable(const ScriptWrappable&) = delete;
  ScriptWrappable& operator=(const ScriptWrappable&) = delete;

  virtual const WrapperTypeInfo* GetWrapperTypeInfo() const = 0;
  const char* GetHumanReadableName() const override;

  template <typename T>
  T* ToImpl() {
    return static_cast<T*>(this);
  }

  virtual v8::Local<v8::Object> AssociateWithWrapper(
      v8::Isolate*,
      v8::Local<v8::Object> wrapper);
  virtual void UnassociateWithWrapper(v8::Isolate* isolate);

  v8::Local<v8::Object> ToV8(ScriptState* script_state);
  v8::Local<v8::Object> ToV8(v8::Isolate* isolate);

  v8::Local<v8::Object> V8Object(v8::Isolate* isolate) const {
    return v8::Local<v8::Object>::New(isolate, wrapper_);
  }

  virtual void Trace(cppgc::Visitor* visitor) const;

  v8::Local<v8::Value> GetMemory(v8::Isolate* isolate) const;
  v8::Local<v8::Value> GetValue(v8::Isolate* isolate,
                                v8::Local<v8::Name> property) const;
  v8::Local<v8::Value> SetValue(v8::Isolate* isolate,
                                v8::Local<v8::Name> property,
                                v8::Local<v8::Value> value) const;
  void ResetMemory();

 protected:
  ScriptWrappable();

 private:
  v8::TracedReference<v8::Object> wrapper_;
  v8::TracedReference<v8::Object> memory_;
};

/**
 * new object in current thread
 */
template <typename T, typename... Args>
T* MakeThreadCppgcObject(Args&&... args) {
  return cppgc::MakeGarbageCollected<T>(
      embd::ThreadState::GetState().AllocationHandle(),
      std::forward<Args>(args)...);
}

/**
 * new object in v8 isolate cppgc pool
 */
template <typename T, typename... Args>
T* MakeIsolateCppgcObject(v8::Isolate* isolate, Args&&... args) {
  return cppgc::MakeGarbageCollected<T>(
      isolate->GetCppHeap()->GetAllocationHandle(),
      std::forward<Args>(args)...);
}

}  // namespace embd
