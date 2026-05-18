#pragma once

#include <v8.h>

namespace embedder {

struct WrapperTypeInfo;

class V8ObjectConstructor {
 public:
  enum class CreationMode {
    kInstallConditionalFeatures,
    kDoNotInstallConditionalFeatures,
  };

  static v8::MaybeLocal<v8::Object> NewInstance(
      v8::Isolate*,
      v8::Local<v8::Function>,
      int argc = 0,
      v8::Local<v8::Value> argv[] = nullptr);

  static void IsValidConstructorMode(
      const v8::FunctionCallbackInfo<v8::Value>&);

  static v8::Local<v8::Function> CreateInterfaceObject(
      const WrapperTypeInfo*,
      v8::Local<v8::Context>,
      v8::Isolate*,
      v8::Local<v8::Function> parent_interface,
      CreationMode);
};

}  // namespace embedder
