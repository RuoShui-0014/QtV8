#pragma once

#include <cppgc/allocation.h>
#include <cppgc/garbage-collected.h>
#include <v8-cppgc.h>
#include <v8-traced-handle.h>
#include <v8.h>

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

namespace embd {

struct WrapperTypeInfo;

class ScriptWrappable : public cppgc::GarbageCollected<ScriptWrappable> {
 public:
  virtual ~ScriptWrappable();

  ScriptWrappable(const ScriptWrappable&) = delete;
  ScriptWrappable& operator=(const ScriptWrappable&) = delete;

  virtual const WrapperTypeInfo* GetWrapperTypeInfo() const = 0;

  template <typename T>
  T* ToImpl() {
    return static_cast<T*>(this);
  }

  static void Wrap(v8::Isolate* isolate,
                   v8::Local<v8::Object> object,
                   const WrapperTypeInfo* wrapper_type_info,
                   ScriptWrappable* wrappable);

  virtual v8::Local<v8::Object> AssociateWithWrapper(
      v8::Isolate*,
      v8::Local<v8::Object> wrapper);

  virtual void UnassociateWithWrapper(v8::Isolate* isolate);

  v8::Local<v8::Object> V8Object(v8::Isolate* isolate) const {
    return v8::Local<v8::Object>::New(isolate, wrapper_);
  }

  v8::Local<v8::Value> GetMemory(v8::Isolate* isolate) const;
  v8::Local<v8::Value> GetValue(v8::Isolate* isolate,
                                v8::Local<v8::Name> property) const;
  v8::Local<v8::Value> SetValue(v8::Isolate* isolate,
                                v8::Local<v8::Name> property,
                                v8::Local<v8::Value> value) const;
  void ResetMemory();

  virtual void Trace(cppgc::Visitor* visitor) const;

 protected:
  ScriptWrappable();

 private:
  v8::TracedReference<v8::Object> wrapper_;
  v8::TracedReference<v8::Object> memory_;
};

template <typename T, typename... Args>
T* MakeThreadCppgcObject(Args&&... args) {
  return cppgc::MakeGarbageCollected<T>(
      v8::Isolate::GetCurrent()->GetCppHeap()->GetAllocationHandle(),
      std::forward<Args>(args)...);
}

/**
 * new object in v8 cppgc pool
 */
template <typename T, typename... Args>
T* MakeCppgcObject(v8::Isolate* isolate, Args&&... args) {
  return cppgc::MakeGarbageCollected<T>(
      isolate->GetCppHeap()->GetAllocationHandle(),
      std::forward<Args>(args)...);
}

}  // namespace embd
