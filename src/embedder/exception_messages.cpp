#include "embedder/exception_messages.h"

#include <format>

#include "base/check.h"

namespace embd {

namespace {

String optionalNameProperty(const String& property) {
  if (property.empty()) {
    return String();
  }
  return " '" + property + "'";
}

String optionalIndexProperty(const String& property) {
  if (!property) {
    return String();
  }
  return " [" + property + "]";
}

}  //  namespace

String ExceptionMessages::AddContextToMessage(v8::ExceptionContext type,
                                              const char* class_name,
                                              const String& property_name,
                                              const String& message) {
  switch (type) {
    case v8::ExceptionContext::kConstructor:
      return ExceptionMessages::FailedToConstruct(class_name, message);
    case v8::ExceptionContext::kOperation:
      return ExceptionMessages::FailedToExecute(property_name, class_name,
                                                message);
    case v8::ExceptionContext::kAttributeGet:
      return ExceptionMessages::FailedToGet(property_name, class_name, message);
    case v8::ExceptionContext::kAttributeSet:
      return ExceptionMessages::FailedToSet(property_name, class_name, message);
    case v8::ExceptionContext::kNamedEnumerator:
      return ExceptionMessages::FailedToEnumerate(class_name, message);
    case v8::ExceptionContext::kIndexedGetter:
    case v8::ExceptionContext::kIndexedDescriptor:
    case v8::ExceptionContext::kIndexedQuery:
      return ExceptionMessages::FailedToGetIndexed(property_name, class_name,
                                                   message);
    case v8::ExceptionContext::kIndexedSetter:
    case v8::ExceptionContext::kIndexedDefiner:
      return ExceptionMessages::FailedToSetIndexed(property_name, class_name,
                                                   message);
    case v8::ExceptionContext::kIndexedDeleter:
      return ExceptionMessages::FailedToDeleteIndexed(property_name, class_name,
                                                      message);
    case v8::ExceptionContext::kNamedGetter:
    case v8::ExceptionContext::kNamedDescriptor:
    case v8::ExceptionContext::kNamedQuery:
      return ExceptionMessages::FailedToGetNamed(property_name, class_name,
                                                 message);
    case v8::ExceptionContext::kNamedSetter:
    case v8::ExceptionContext::kNamedDefiner:
      return ExceptionMessages::FailedToSetNamed(property_name, class_name,
                                                 message);
    case v8::ExceptionContext::kNamedDeleter:
      return ExceptionMessages::FailedToDeleteNamed(property_name, class_name,
                                                    message);
    case v8::ExceptionContext::kUnknown:
      return message;
  }
  //   NOTREACHED();
}

String ExceptionMessages::FailedToConvertJSValue(const char* type) {
  return std::format("Failed to convert value to '{}'.", type);
}

String ExceptionMessages::FailedToConstruct(const char* type,
                                            const String& detail) {
  String type_string = String(type);
  if (type_string.empty()) {
    return detail;
  }
  return "Failed to construct '" + type_string +
         (!detail.empty() ? String("': " + detail) : String("'"));
}

String ExceptionMessages::FailedToEnumerate(const char* type,
                                            const String& detail) {
  return "Failed to enumerate the properties of '" + String(type) +
         (!detail.empty() ? String("': " + detail) : String("'"));
}

String ExceptionMessages::FailedToExecute(const String& method,
                                          const char* type,
                                          const String& detail) {
  return "Failed to execute '" + method + "' on '" + String(type) +
         (!detail.empty() ? String("': " + detail) : String("'"));
}

String ExceptionMessages::FailedToGet(const String& property,
                                      const char* type,
                                      const String& detail) {
  return "Failed to read the '" + property + "' property from '" +
         String(type) + "': " + detail;
}

String ExceptionMessages::FailedToSet(const String& property,
                                      const char* type,
                                      const String& detail) {
  return "Failed to set the '" + property + "' property on '" + String(type) +
         "': " + detail;
}

String ExceptionMessages::FailedToDelete(const String& property,
                                         const char* type,
                                         const String& detail) {
  return "Failed to delete the '" + property + "' property from '" +
         String(type) + "': " + detail;
}

String ExceptionMessages::FailedToGetIndexed(const String& property,
                                             const char* type,
                                             const String& detail) {
  return "Failed to read an indexed property" +
         optionalIndexProperty(property) + " from '" + String(type) +
         "': " + detail;
}

String ExceptionMessages::FailedToSetIndexed(const String& property,
                                             const char* type,
                                             const String& detail) {
  return "Failed to set an indexed property" + optionalIndexProperty(property) +
         " on '" + String(type) + "': " + detail;
}

String ExceptionMessages::FailedToDeleteIndexed(const String& property,
                                                const char* type,
                                                const String& detail) {
  return "Failed to delete an indexed property" +
         optionalIndexProperty(property) + " from '" + String(type) +
         "': " + detail;
}

String ExceptionMessages::FailedToGetNamed(const String& property,
                                           const char* type,
                                           const String& detail) {
  return "Failed to read a named property" + optionalNameProperty(property) +
         " from '" + String(type) + "': " + detail;
}

String ExceptionMessages::FailedToSetNamed(const String& property,
                                           const char* type,
                                           const String& detail) {
  return "Failed to set a named property" + optionalNameProperty(property) +
         " on '" + String(type) + "': " + detail;
}

String ExceptionMessages::FailedToDeleteNamed(const String& property,
                                              const char* type,
                                              const String& detail) {
  return "Failed to delete a named property" + optionalNameProperty(property) +
         " from '" + String(type) + "': " + detail;
}

String ExceptionMessages::ConstructorNotCallableAsFunction(const char* type) {
  return FailedToConstruct(type,
                           "Please use the 'new' operator, this DOM object "
                           "constructor cannot be called as a function.");
}

String ExceptionMessages::ConstructorCalledAsFunction() {
  return (
      "Please use the 'new' operator, this DOM object constructor cannot "
      "be called as a function.");
}

String ExceptionMessages::IncorrectPropertyType(const String& property,
                                                const String& detail) {
  return "The '" + property + "' property " + detail;
}

String ExceptionMessages::InvalidArity(const char* expected,
                                       unsigned provided) {
  return "Valid arities are: " + String(expected) + ", but " +
         String::Number(provided) + " arguments provided.";
}

String ExceptionMessages::ArgumentNullOrIncorrectType(
    int argument_index,
    const String& expected_type) {
  return "The " + OrdinalNumber(argument_index) +
         " argument provided is either null, or an invalid " + expected_type +
         " object.";
}

String ExceptionMessages::ArgumentNotOfType(int argument_index,
                                            const char* expected_type) {
  return std::format("parameter {} is not of type '%s'.", argument_index + 1,
                     expected_type);
}

String ExceptionMessages::NotASequenceTypeProperty(
    const String& property_name) {
  return "'" + property_name +
         "' property is neither an array, nor does it have indexed properties.";
}

String ExceptionMessages::NotEnoughArguments(unsigned expected,
                                             unsigned provided) {
  return String::Number(expected) + " argument" + (expected > 1 ? "s" : "") +
         " required, but only " + String::Number(provided) + " present.";
}

String ExceptionMessages::NotAFiniteNumber(double value, const char* name) {
  BT_DCHECK(!std::isfinite(value));
  return std::format("The {} is {}.", name,
                     std::isinf(value) ? "infinite" : "not a number");
}

// String ExceptionMessages::NotAFiniteNumber(const Decimal& value,
//                                            const char* name) {
//   BT_DCHECK(!value.IsFinite());
//   return std::format("The {} is {}.", name,
//                      value.IsInfinity() ? "infinite" : "not a number");
// }

String ExceptionMessages::OrdinalNumber(int number) {
  String suffix("th");
  switch (number % 10) {
    case 1:
      if (number % 100 != 11) {
        suffix = "st";
      }
      break;
    case 2:
      if (number % 100 != 12) {
        suffix = "nd";
      }
      break;
    case 3:
      if (number % 100 != 13) {
        suffix = "rd";
      }
      break;
  }
  return String::Number(number) + suffix;
}

String ExceptionMessages::IndexExceedsMaximumBound(const char* name,
                                                   bool eq,
                                                   const String& given,
                                                   const String& bound) {
  return "The " + String(name) + " provided (" + given + ") is greater than " +
         (eq ? "or equal to " : "") + "the maximum bound (" + bound + ").";
}

String ExceptionMessages::IndexExceedsMinimumBound(const char* name,
                                                   bool eq,
                                                   const String& given,
                                                   const String& bound) {
  return "The " + String(name) + " provided (" + given + ") is less than " +
         (eq ? "or equal to " : "") + "the minimum bound (" + bound + ").";
}

String ExceptionMessages::IndexOutsideRange(const char* name,
                                            const String& given,
                                            const String& lower_bound,
                                            BoundType lower_type,
                                            const String& upper_bound,
                                            BoundType upper_type) {
  return "The " + String(name) + " provided (" + given +
         ") is outside the range " +
         (lower_type == kExclusiveBound ? '(' : '[') + lower_bound + ", " +
         upper_bound + (upper_type == kExclusiveBound ? ')' : ']') + ".";
}

// String ExceptionMessages::ReadOnly(const char* detail) {
//   DEFINE_STATIC_LOCAL(String, read_only, ("This object is read-only."));
//   return detail ? std::format("This object is read-only, because {}.",
//   detail)
//                 : read_only;
// }

String ExceptionMessages::SharedArrayBufferNotAllowed(
    const char* expected_type) {
  return std::format("The provided {} value must not be shared.",
                     expected_type);
}

String ExceptionMessages::ResizableArrayBufferNotAllowed(
    const char* expected_type) {
  return std::format("The provided {} value must not be resizable.",
                     expected_type);
}

String ExceptionMessages::ValueNotOfType(const char* expected_type) {
  return std::format("The provided value is not of type '{}'.", expected_type);
}

// template <>
// String ExceptionMessages::FormatNumber<float>(float number) {
//   return FormatPotentiallyNonFiniteNumber(number);
// }

// template <>
// String ExceptionMessages::FormatNumber<double>(double number) {
//   return FormatPotentiallyNonFiniteNumber(number);
// }

}  // namespace embd
