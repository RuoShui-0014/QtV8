#pragma once

#include <v8.h>

#include "base/config.h"
#include "embedder/emb_string.h"
#include "embedder/exception_code.h"

namespace embd {

class DummyExceptionStateForTesting;

class BASE_EXPORT ExceptionState {
 public:
  using CreateDOMExceptionFunction =
      v8::Local<v8::Value> (*)(v8::Isolate*,
                               DOMExceptionCode,
                               const String& sanitized_message,
                               const String& unsanitized_message);

  static void SetCreateDOMExceptionFunction(CreateDOMExceptionFunction);

  explicit ExceptionState(v8::Isolate* isolate);
  ~ExceptionState();

  ExceptionState(const ExceptionState&) = delete;
  ExceptionState& operator=(const ExceptionState&) = delete;

  // Throws a DOMException due to the given exception code.
  // void ThrowDOMException(DOMExceptionCode, const embd::String& message);

  // Throws a DOMException with SECURITY_ERR.
  void ThrowSecurityError(const embd::String& sanitized_message,
                          const embd::String& unsanitized_message = String());

  // Throws an ECMAScript Error object.
  void ThrowRangeError(const embd::String& message);
  void ThrowTypeError(const embd::String& message);

  // Throws WebAssembly Error object.
  void ThrowWasmCompileError(const embd::String& message);

  // void ThrowDOMException(DOMExceptionCode, const char* message);
  void ThrowSecurityError(const char* sanitized_message,
                          const char* unsanitized_message = nullptr);
  void ThrowRangeError(const char* message);
  void ThrowTypeError(const char* message);
  void ThrowWasmCompileError(const char* message);

  // Report the given value as the exception being thrown, but rethrow it
  // immediately via the v8::TryCatch instead of in the destructor.
  void RethrowV8Exception(v8::TryCatch&);

  // Returns true if there is a pending exception.
  bool HadException() const { return had_exception_; }

  explicit ExceptionState(DummyExceptionStateForTesting& dummy_derived);

 private:
  void SetExceptionInfo(ExceptionCode, const String&);
  // Since DOMException is defined in core/, we need a dependency injection in
  // order to create a DOMException in platform/.
  static CreateDOMExceptionFunction s_create_dom_exception_func_;

 private:
  v8::Isolate* isolate_;
  bool had_exception_ = false;
  bool swallow_all_exceptions_ = false;
};

class BASE_EXPORT DummyExceptionStateForTesting final : public ExceptionState {
 public:
  DummyExceptionStateForTesting() : ExceptionState(*this) {}

  ExceptionCode Code() const { return code_; }
  template <typename T>
  T CodeAs() const {
    return static_cast<T>(Code());
  }
  const String& Message() const { return message_; }

 private:
  friend class ExceptionState;
  ExceptionCode code_ = 0;
  String message_;
};

}  // namespace embd
