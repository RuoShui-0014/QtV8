#pragma once

#include <string>
#include <string_view>
#include <type_traits>

#include "base/config.h"

namespace embd {

using String16 = std::u16string;

class BASE_EXPORT String {
 public:
  enum class State { Null, Empty, NonEmpty };

  // 构造
  String();
  String(std::nullptr_t);
  String(const char* str);
  String(const std::string& str);
  String(std::string&& str) noexcept;
  String(std::string_view sv);

  // 静态工厂：将任意整型转换为 String（如 String::Number(42)）
  template <typename T, typename = std::enable_if_t<std::is_integral_v<T>>>
  static String Number(T value) {
    return String(std::to_string(value));
  }

  // 拷贝 / 移动构造
  String(const String& other);
  String(String&& other) noexcept;

  // 析构
  ~String();

  // 拷贝 / 移动赋值
  String& operator=(const String& other);
  String& operator=(String&& other) noexcept;

  // 其他赋值
  String& operator=(const char* str);
  String& operator=(const std::string& str);
  String& operator=(std::string&& str) noexcept;
  String& operator=(std::string_view sv);
  String& operator=(std::nullptr_t);

  // 交换
  void swap(String& other) noexcept;

  // 状态查询
  bool IsNull() const;
  bool IsEmpty() const;
  bool HasContent() const;
  bool empty() const;

  // 获取内容（兼容 V8 StringResource 等场景）
  const std::string& GetString() const;
  const char* Utf8Data() const;
  const char* data() const;
  const char* c_str() const;
  size_t length() const;
  size_t Length() const;
  size_t size() const noexcept { return data_.size(); }
  void resize(size_t size) { data_.resize(size); }

  // 隐式转换
  operator std::string() const { return HasContent() ? data_ : std::string{}; }
  operator std::string_view() const {
    return HasContent() ? std::string_view{data_} : std::string_view{};
  }
  explicit operator bool() const { return HasContent(); }

  // 比较
  bool operator==(const String& other) const;
  bool operator!=(const String& other) const { return !(*this == other); }

  // 字符拼接（复合赋值）
  String& operator+=(const String& other);
  String& operator+=(const char* str);
  String& operator+=(const std::string& str);
  String& operator+=(std::string_view sv);
  String& operator+=(char ch);

  // 字符拼接（+ 返回新对象）
  String operator+(const String& other) const;
  String operator+(const char* str) const;
  String operator+(const std::string& str) const;
  String operator+(std::string_view sv) const;
  String operator+(char ch) const;

 private:
  // 根据 data_ 内容刷新状态（拼接后调用）
  void UpdateState();

  State state_{State::Null};
  std::string data_;
};

// 非成员拼接：支持 "..." + String、std::string + String、char + String 等
String operator+(const char* lhs, const String& rhs);
String operator+(const std::string& lhs, const String& rhs);
String operator+(std::string_view lhs, const String& rhs);
String operator+(char lhs, const String& rhs);

}  // namespace embd
