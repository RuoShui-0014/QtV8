#pragma once

#include "base/check.h"
#include "base/config.h"
#include "embedder/dictionary_base.h"
#include "embedder/emb_string.h"
#include "embedder/script_state.h"
#include "v8-traced-handle.h"

namespace embd {

class CallbackFunctionBase;

class BASE_EXPORT ScriptValue final {
 public:
  template <typename T>
    requires(std::derived_from<T, DictionaryBase> ||
             std::derived_from<T, ScriptWrappable> ||
             std::derived_from<T, CallbackFunctionBase>)
  static ScriptValue From(ScriptState* script_state, T* value) {
    return ScriptValue{script_state->GetIsolate(),
                       value->ToV8(script_state->GetIsolate())};
  }

  ScriptValue() = default;

  ScriptValue(v8::Isolate* isolate, v8::Local<v8::Value> value)
      : isolate_{isolate}, value_{isolate, value} {}

  ScriptValue(ScriptState* script_state, v8::Local<v8::Value> value)
      : isolate_{script_state->GetIsolate()},
        value_{script_state->GetIsolate(), value} {}

  ~ScriptValue() { value_.Reset(); }

  ScriptValue(const ScriptValue& value) = default;

  // Prefer getting the Isolate from ScriptState or similar.
  v8::Isolate* GetIsolate() const {
    BT_DCHECK(!IsEmpty());
    return isolate_;
  }

  ScriptValue& operator=(const ScriptValue& value) = default;

  bool operator==(const ScriptValue& value) const {
    if (IsEmpty()) {
      return value.IsEmpty();
    }
    if (value.IsEmpty()) {
      return false;
    }
    return value_ == value.value_;
  }

  bool operator!=(const ScriptValue& value) const { return !operator==(value); }

  bool IsFunction() const {
    BT_DCHECK(!IsEmpty());
    v8::Local<v8::Value> value{V8Value()};
    return !value.IsEmpty() && value->IsFunction();
  }

  bool IsNull() const {
    BT_DCHECK(!IsEmpty());
    v8::Local<v8::Value> value{V8Value()};
    return !value.IsEmpty() && value->IsNull();
  }

  bool IsUndefined() const {
    BT_DCHECK(!IsEmpty());
    v8::Local<v8::Value> value{V8Value()};
    return !value.IsEmpty() && value->IsUndefined();
  }

  bool IsObject() const {
    BT_DCHECK(!IsEmpty());
    v8::Local<v8::Value> value{V8Value()};
    return !value.IsEmpty() && value->IsObject();
  }

  bool IsEmpty() const { return value_.IsEmpty(); }

  void Clear() { value_.Reset(); }

  v8::Local<v8::Value> V8Value() const;
  v8::Local<v8::Value> V8ValueFor(ScriptState*) const;

  bool ToString(String&) const;

  static ScriptValue CreateNull(v8::Isolate*);

  void Trace(cppgc::Visitor* visitor) const { visitor->Trace(value_); }

 private:
  v8::Isolate* isolate_{};
  v8::TracedReference<v8::Value> value_;
};

class BASE_EXPORT ScriptObject final {
 public:
  template <typename T>
    requires(std::derived_from<T, DictionaryBase> ||
             std::derived_from<T, ScriptWrappable>)
  static ScriptObject From(ScriptState* script_state, T* value) {
    return ScriptObject{script_state->GetIsolate(),
                        value->ToV8(script_state->GetIsolate())};
  }

  ScriptObject() = default;
  ScriptObject(v8::Isolate* isolate, v8::Local<v8::Value> value)
      : object_(isolate, value) {
    BT_CHECK(!value.IsEmpty());
    BT_CHECK(value->IsObject() || value->IsNull());
  }

  static ScriptObject CreateNull(v8::Isolate* isolate) {
    return ScriptObject{isolate, v8::Null(isolate)};
  }

  v8::Local<v8::Object> V8Object() const {
    BT_CHECK(object_.IsObject());
    return object_.V8Value().As<v8::Object>();
  }

  v8::Local<v8::Object> V8ObjectFor(ScriptState* script_state) const {
    BT_CHECK(object_.IsObject());
    return object_.V8ValueFor(script_state).As<v8::Object>();
  }

  bool IsNull() const { return object_.IsNull(); }

  void Clear() { object_.Clear(); }

  // NOLINTNEXTLINE(google-explicit-constructor)
  operator const ScriptValue&() const { return object_; }
  // NOLINTNEXTLINE(google-explicit-constructor)
  operator ScriptValue&() { return object_; }

  bool operator==(const ScriptObject& object) const {
    return object_ == object.object_;
  }

  bool operator!=(const ScriptObject& object) const {
    return !operator==(object);
  }

  void Trace(cppgc::Visitor* visitor) const { visitor->Trace(object_); }

 private:
  ScriptValue object_;
};

}  // namespace embd
