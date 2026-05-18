#pragma once

#include "embedder/v8_binding.h"

namespace embedder {

class ExceptionMessages {
 public:
  static v8::Local<v8::String> ConstructorCalledAsFunction() {
    return V8String(
        "Please use the 'new' operator, this DOM object constructor cannot be "
        "called as a function.");
  }
  static v8::Local<v8::String> ConstructorNew() {
    return V8String("Illegal constructor");
  }
};

class ErrorMsgs {
 public:
  static v8::Local<v8::Value> InstancedError(v8::Isolate* isolate) {
    return v8::Exception::TypeError(
        V8String(isolate,
                 "The interface had instanced by using .GetConstructor() or "
                 ".GetPrototype() or .GetInstance(), can`t set."));
  }
  static void CustomError(v8::Isolate* isolate, const char* error) {
    isolate->ThrowException(v8::Exception::TypeError(V8String(isolate, error)));
  }
  static v8::Local<v8::Value> ConstructorCalledAsFunction(
      v8::Isolate* isolate) {
    return v8::Exception::TypeError(
        V8String(isolate,
                 "Please use the 'new' operator, this DOM object constructor "
                 "cannot be called as a function."));
  }
  static void ConstructorError(v8::Isolate* isolate) {
    isolate->ThrowException(v8::Exception::TypeError(
        V8AtomicString(isolate, "Illegal constructor")));
  }
  static void InvocationError(v8::Isolate* isolate) {
    isolate->ThrowException(v8::Exception::TypeError(
        V8AtomicString(isolate, "Illegal invocation")));
  }
  static v8::Local<v8::Value> InterfaceError(v8::Isolate* isolate) {
    return v8::Exception::TypeError(
        V8String(isolate, "Not find interface template."));
  }
  static v8::Local<v8::Value> ArgumentsError(v8::Isolate* isolate,
                                             const char* error) {
    return v8::Exception::TypeError(V8String(isolate, error));
  }
};

}  // namespace embedder
