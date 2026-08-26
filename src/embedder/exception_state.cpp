#include "embedder/exception_state.h"

#include "base/check.h"
// #include "core/dom/dom_exception.h"
#include "embedder/script_state.h"
#include "embedder/v8_throw_exception.h"
#include "v8-exception.h"
#include "v8-object.h"
#include "v8-value.h"

namespace embd {

ExceptionState::CreateDOMExceptionFunction
    ExceptionState::s_create_dom_exception_func_ = nullptr;

// static
void ExceptionState::SetCreateDOMExceptionFunction(
    CreateDOMExceptionFunction func) {
  BT_DCHECK(!s_create_dom_exception_func_);
  s_create_dom_exception_func_ = func;
  BT_DCHECK(s_create_dom_exception_func_);
}

ExceptionState::ExceptionState(v8::Isolate* isolate) : isolate_{isolate} {}
ExceptionState::~ExceptionState() = default;

void ExceptionState::ThrowSecurityError(const char* sanitized_message,
                                        const char* unsanitized_message) {
  ThrowSecurityError(String(sanitized_message), String(unsanitized_message));
}

void ExceptionState::ThrowRangeError(const char* message) {
  ThrowRangeError(String(message));
}

void ExceptionState::ThrowTypeError(const char* message) {
  ThrowTypeError(String(message));
}

void ExceptionState::ThrowWasmCompileError(const char* message) {
  ThrowWasmCompileError(String(message));
}

// void ExceptionState::ThrowDOMException(DOMExceptionCode exception_code,
//                                        const char* message) {
//   ThrowDOMException(exception_code, String(message));
// }

void ExceptionState::SetExceptionInfo(ExceptionCode exception_code,
                                      const String& message) {
  had_exception_ = true;
  if (!swallow_all_exceptions_) {
    return;
  }
  BT_CHECK(exception_code);
  // `swallow_all_exceptions_` is only set to true in the delegated
  // for `DummyExceptionStateForTesting`, so this static_cast is safe.
  auto* dummy_this = static_cast<DummyExceptionStateForTesting*>(this);
  dummy_this->code_ = exception_code;
  dummy_this->message_ = message;
}

// void ExceptionState::ThrowDOMException(DOMExceptionCode exception_code,
//                                        const String& message) {
//   SetExceptionInfo(ToExceptionCode(exception_code), message);
//   if (isolate_) {
//     // BT_DCHECK(s_create_dom_exception_func_);
//     // v8::Local<v8::Value> exception = s_create_dom_exception_func_(
//     //     isolate_, exception_code, message, String());
//     v8::Local<v8::Value> exception_obj;
//     if (isolate_->IsExecutionTerminating()) {
//       exception_obj = v8::Local<v8::Value>();
//     } else {
//       auto* dom_exception = embd::MakeThreadCppgcObject<dweb::DOMException>(
//           exception_code, message, embd::String());
//       auto current_context = isolate_->GetCurrentContext();
//       exception_obj = dom_exception->ToV8(isolate_);
//       v8::Exception::CaptureStackTrace(current_context,
//                                        exception_obj.As<v8::Object>());
//     }
//     V8ThrowException::ThrowException(isolate_, exception_obj);
//   }
// }

void ExceptionState::ThrowSecurityError(const String& sanitized_message,
                                        const String& unsanitized_message) {
  SetExceptionInfo(ToExceptionCode(DOMExceptionCode::kSecurityError),
                   sanitized_message);
  if (isolate_) {
    v8::Local<v8::Value> exception =
        s_create_dom_exception_func_(isolate_, DOMExceptionCode::kSecurityError,
                                     sanitized_message, unsanitized_message);
    V8ThrowException::ThrowException(isolate_, exception);
  }
}

void ExceptionState::ThrowRangeError(const String& message) {
  SetExceptionInfo(ToExceptionCode(ESErrorType::kRangeError), message);
  if (isolate_) {
    V8ThrowException::ThrowRangeError(isolate_, message);
  }
}

void ExceptionState::ThrowTypeError(const String& message) {
  SetExceptionInfo(ToExceptionCode(ESErrorType::kTypeError), message);
  if (isolate_) {
    V8ThrowException::ThrowTypeError(isolate_, message);
  }
}

void ExceptionState::ThrowWasmCompileError(const String& message) {
  SetExceptionInfo(ToExceptionCode(ESErrorType::kWasmCompileError), message);
  if (isolate_) {
    V8ThrowException::ThrowWasmCompileError(isolate_, message);
  }
}

void ExceptionState::RethrowV8Exception(v8::TryCatch& try_catch) {
  SetExceptionInfo(
      static_cast<ExceptionCode>(InternalExceptionType::kRethrownException),
      String());
  if (isolate_) {
    try_catch.ReThrow();
  }
}

ExceptionState::ExceptionState(DummyExceptionStateForTesting& dummy_derived)
    : isolate_(nullptr), swallow_all_exceptions_(true) {
  BT_DCHECK(this == &dummy_derived);
}

}  // namespace embd
