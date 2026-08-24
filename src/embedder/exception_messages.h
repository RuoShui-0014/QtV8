#pragma once

#include "embedder/v8_binding.h"
#include "v8-isolate.h"

namespace embd {

class BASE_EXPORT ExceptionMessages {
  ExceptionMessages() = delete;
  ExceptionMessages(const ExceptionMessages&) = delete;
  ExceptionMessages& operator=(const ExceptionMessages&) = delete;
  void* operator new(size_t) = delete;
  void* operator new(size_t, void*) = delete;

 public:
  enum BoundType {
    kInclusiveBound,
    kExclusiveBound,
  };

  static String AddContextToMessage(v8::ExceptionContext type,
                                    const char* class_name,
                                    const String& property_name,
                                    const String& message);

  static String ArgumentNullOrIncorrectType(int argument_index,
                                            const String& expected_type);
  static String ArgumentNotOfType(int argument_index,
                                  const char* expected_type);
  static String ConstructorNotCallableAsFunction(const char* type);
  static String ConstructorCalledAsFunction();

  static String FailedToConvertJSValue(const char* type);

  static String FailedToConstruct(const char* type, const String& detail);
  static String FailedToEnumerate(const char* type, const String& detail);
  static String FailedToExecute(const char* method,
                                const char* type,
                                const String& detail) {
    return FailedToExecute(String(method), type, detail);
  }
  static String FailedToExecute(const String& method,
                                const char* type,
                                const String& detail);
  static String FailedToGet(const String& property,
                            const char* type,
                            const String& detail);
  static String FailedToSet(const String& property,
                            const char* type,
                            const String& detail);
  static String FailedToDelete(const String& property,
                               const char* type,
                               const String& detail);
  static String FailedToGetIndexed(const String& property,
                                   const char* type,
                                   const String& detail);
  static String FailedToSetIndexed(const String& property,
                                   const char* type,
                                   const String& detail);
  static String FailedToDeleteIndexed(const String& property,
                                      const char* type,
                                      const String& detail);
  static String FailedToGetNamed(const String& property,
                                 const char* type,
                                 const String& detail);
  static String FailedToSetNamed(const String& property,
                                 const char* type,
                                 const String& detail);
  static String FailedToDeleteNamed(const String& property,
                                    const char* type,
                                    const String& detail);

  template <typename NumType>
  static String FormatNumber(NumType number) {
    return FormatFiniteNumber(number);
  }

  static String IncorrectPropertyType(const String& property,
                                      const String& detail);

  template <typename NumberType>
  static String IndexExceedsMaximumBound(const char* name,
                                         NumberType given,
                                         NumberType bound) {
    return IndexExceedsMaximumBound(name, given == bound, FormatNumber(given),
                                    FormatNumber(bound));
  }

  template <typename NumberType>
  static String IndexExceedsMinimumBound(const char* name,
                                         NumberType given,
                                         NumberType bound) {
    return IndexExceedsMinimumBound(name, given == bound, FormatNumber(given),
                                    FormatNumber(bound));
  }

  template <typename NumberType>
  static String IndexOutsideRange(const char* name,
                                  NumberType given,
                                  NumberType lower_bound,
                                  BoundType lower_type,
                                  NumberType upper_bound,
                                  BoundType upper_type) {
    return IndexOutsideRange(name, FormatNumber(given),
                             FormatNumber(lower_bound), lower_type,
                             FormatNumber(upper_bound), upper_type);
  }

  static String InvalidArity(const char* expected, unsigned provided);

  static String NotASequenceTypeProperty(const String& property_name);
  static String NotAFiniteNumber(double value,
                                 const char* name = "value provided");
  // static String NotAFiniteNumber(const Decimal& value,
  //                                const char* name = "value provided");

  static String NotEnoughArguments(unsigned expected, unsigned provided);

  // static String ReadOnly(const char* detail = nullptr);

  static String SharedArrayBufferNotAllowed(const char* expected_type);

  static String ResizableArrayBufferNotAllowed(const char* expected_type);

  static String ValueNotOfType(const char* expected_type);

 private:
  // template <typename NumType>
  // static String FormatFiniteNumber(NumType number) {
  //   if (number > 1e20 || number < -1e20) {
  //     return String::Format("%e", 1.0 * number);
  //   }
  //   return String::Number(number);
  // }

  // template <typename NumType>
  // static String FormatPotentiallyNonFiniteNumber(NumType number) {
  //   if (std::isnan(number)) {
  //     return "NaN";
  //   }
  //   if (std::isinf(number)) {
  //     return number > 0 ? "Infinity" : "-Infinity";
  //   }
  //   if (number > 1e20 || number < -1e20) {
  //     return String::Format("%e", number);
  //   }
  //   return String::Number(number);
  // }

  static String OrdinalNumber(int number);

  static String IndexExceedsMaximumBound(const char* name,
                                         bool eq,
                                         const String& given,
                                         const String& bound);

  static String IndexExceedsMinimumBound(const char* name,
                                         bool eq,
                                         const String& given,
                                         const String& bound);

  static String IndexOutsideRange(const char* name,
                                  const String& given,
                                  const String& lower_bound,
                                  BoundType lower_type,
                                  const String& upper_bound,
                                  BoundType upper_type);
};

// template <>
// BASE_EXPORT String ExceptionMessages::FormatNumber<float>(float number);

// template <>
// BASE_EXPORT String ExceptionMessages::FormatNumber<double>(double
// number);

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

}  // namespace embd
