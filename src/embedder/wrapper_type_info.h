#pragma once

#include <v8-cppgc.h>
#include <v8.h>

namespace embd {

class ScriptWrappable;

using InstallInterfaceTemplateFuncType = void (*)(v8::Isolate*,
                                                  v8::Local<v8::Template>);
using InstallContextDependentPropertiesFuncType =
    void (*)(v8::Isolate*,
             v8::Local<v8::Context>,
             v8::Local<v8::Object>,
             v8::Local<v8::Object>,
             v8::Local<v8::Object>,
             v8::Local<v8::Template>);

static constexpr int kV8DOMWrapperTypeIndex = 0;
static constexpr int kV8DOMWrapperObjectIndex = 1;
static constexpr int kV8DefaultWrapperInternalFieldCount = 2;
static constexpr int kV8PrototypeInternalFieldcount = 1;

enum ContextEmbedderDataFields {
  kDebugIdIndex = v8::Context::kDebugIdIndex,
  kPerContextDataStartIndex,
};

enum CppGCEmbedder : uint16_t {
  kCppGCEmbedderID = 1,
};

struct WrapperTypeInfo final {
  enum WrapperTypePrototype {
    kWrapperTypeObjectPrototype,
    kWrapperTypeNoPrototype,
  };

  enum WrapperClassId {
    kNoInternalFieldClassId = 0,
    kNodeClassId = 1,
    kObjectClassId,
    kCustomWrappableId,
  };

  enum ActiveScriptWrappableInheritance {
    kNotInheritFromActiveScriptWrappable,
    kInheritFromActiveScriptWrappable,
  };

  enum IdlDefinitionKind {
    kIdlInterface,
    kIdlNamespace,
    kIdlCallbackInterface,
    kIdlBufferSourceType,
    kIdlObservableArray,
    kIdlSyncIterator,
    kCustomWrappableKind,
  };

  v8::Local<v8::Template> GetV8ClassTemplate(v8::Isolate* isolate) const;

  bool IsActiveScriptWrappable() const {
    return active_script_wrappable_inheritance ==
           kInheritFromActiveScriptWrappable;
  }

  // This field must be the first member of the struct WrapperTypeInfo.
  // See also static_assert() in .cpp file.
  uint16_t cpp_gc_embedder;
  InstallInterfaceTemplateFuncType install_interface_template_func;
  InstallContextDependentPropertiesFuncType
      install_context_dependent_props_func;
  // bindings::V8InterfaceBridgeBase::InstallContextDependentPropertiesFuncType
  //     install_context_dependent_props_func;
  const char* interface_name;
  const WrapperTypeInfo* parent_class;
  v8::CppHeapPointerTag this_tag;
  v8::CppHeapPointerTag max_subclass_tag;
  unsigned wrapper_type_prototype : 2;  // WrapperTypePrototype
  unsigned wrapper_class_id : 2;        // WrapperClassId
  unsigned                              // ActiveScriptWrappableInheritance
      active_script_wrappable_inheritance : 1;
  unsigned idl_definition_kind : 3;  // IdlDefinitionKind
};

template <typename T, int offset>
inline T* GetInternalField(const v8::TracedReference<v8::Object>& global) {
  return static_cast<T*>(
      v8::Object::GetAlignedPointerFromInternalField(global, offset));
}

template <typename T, int offset>
inline T* GetInternalField(v8::Local<v8::Object> wrapper) {
  return static_cast<T*>(wrapper->GetAlignedPointerFromInternalField(offset));
}

template <typename T, int offset>
inline T* GetInternalField(v8::Object* wrapper) {
  return static_cast<T*>(wrapper->GetAlignedPointerFromInternalField(offset));
}

inline ScriptWrappable* ToScriptWrappable(
    const v8::TracedReference<v8::Object>& wrapper) {
  return GetInternalField<ScriptWrappable, kV8DOMWrapperObjectIndex>(wrapper);
}

inline ScriptWrappable* ToScriptWrappable(v8::Local<v8::Object> wrapper) {
  return GetInternalField<ScriptWrappable, kV8DOMWrapperObjectIndex>(wrapper);
}

inline ScriptWrappable* ToScriptWrappable(v8::Object* wrapper) {
  return GetInternalField<ScriptWrappable, kV8DOMWrapperObjectIndex>(wrapper);
}

inline void* ToUntypedWrappable(
    const v8::TracedReference<v8::Object>& wrapper) {
  return GetInternalField<void, kV8DOMWrapperObjectIndex>(wrapper);
}

inline void* ToUntypedWrappable(v8::Local<v8::Object> wrapper) {
  return GetInternalField<void, kV8DOMWrapperObjectIndex>(wrapper);
}

inline const WrapperTypeInfo* ToWrapperTypeInfo(
    const v8::TracedReference<v8::Object>& wrapper) {
  return GetInternalField<WrapperTypeInfo, kV8DOMWrapperTypeIndex>(wrapper);
}

inline const WrapperTypeInfo* ToWrapperTypeInfo(v8::Local<v8::Object> wrapper) {
  return GetInternalField<WrapperTypeInfo, kV8DOMWrapperTypeIndex>(wrapper);
}

}  // namespace embd
