#pragma once

#include <v8-cppgc.h>
#include <v8.h>

#include "embedder/version_macros.h"
#include "v8-template.h"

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
  kScriptStateDataStartIndex,
};

enum CppGCEmbedder : uint16_t {
#ifdef ADDON
  kCppGCEmbedderID = 0x90de,
#else
  kCppGCEmbedderID = 1,
#endif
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
  v8::Local<v8::FunctionTemplate> GetV8FunctionTemplate(
      v8::Isolate* isolate) const;
  v8::Local<v8::ObjectTemplate> GetV8PrototypeTemplate(
      v8::Isolate* isolate) const;
  v8::Local<v8::ObjectTemplate> GetV8InstanceTemplate(
      v8::Isolate* isolate) const;

  bool Equals(const WrapperTypeInfo* that) const { return this == that; }

  bool IsSubclass(const WrapperTypeInfo* that) const {
    for (const WrapperTypeInfo* current = this; current;
         current = current->parent_class) {
      if (current == that) {
        return true;
      }
    }

    return false;
  }

  bool SupportsDroppingWrapper() const {
    return wrapper_class_id != kNoInternalFieldClassId;
  }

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
  const char* interface_name;
  const WrapperTypeInfo* parent_class;
#if V8_AT_LEAST(13, 0, 0)
  v8::CppHeapPointerTag this_tag;
  v8::CppHeapPointerTag max_subclass_tag;
  v8::CppHeapPointerTagRange tag_range;
#endif
  unsigned wrapper_type_prototype : 2;  // WrapperTypePrototype
  unsigned wrapper_class_id : 2;        // WrapperClassId
  unsigned                              // ActiveScriptWrappableInheritance
      active_script_wrappable_inheritance : 1;
  unsigned idl_definition_kind : 3;  // IdlDefinitionKind
};

template <typename T>
inline T* ToWrappableUnsafe(v8::Isolate* isolate,
                            const WrapperTypeInfo* wrapper_type_info,
                            v8::Local<v8::Object> value) {
#if V8_AT_LEAST(13, 0, 0)
  return static_cast<T*>(v8::Object::Unwrap<ScriptWrappable>(
      isolate, value, wrapper_type_info->tag_range));
#else
  return static_cast<T*>(value->GetAlignedPointerFromInternalField(
      isolate, kV8DOMWrapperObjectIndex));
#endif
}

template <typename T>
inline T* ToWrappableUnsafe(v8::Isolate* isolate, v8::Local<v8::Object> value) {
#if V8_AT_LEAST(13, 0, 0)
  return static_cast<T*>(v8::Object::Unwrap<ScriptWrappable>(
      isolate, value, T::GetStaticWrapperTypeInfo()->tag_range));
#else
  return static_cast<T*>(value->GetAlignedPointerFromInternalField(
      isolate, kV8DOMWrapperObjectIndex));
#endif
}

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

}  // namespace embd
