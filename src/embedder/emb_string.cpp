#include "embedder/emb_string.h"

#include <string_view>
#include <utility>

namespace embd {

// ---- 构造 ----

String::String() = default;

String::String(std::nullptr_t) {}

String::String(const char* str) {
  if (!str) {
    state_ = State::Null;
  } else if (str[0] == '\0') {
    state_ = State::Empty;
  } else {
    state_ = State::NonEmpty;
    data_ = str;
  }
}

String::String(const std::string& str) {
  if (str.empty()) {
    state_ = State::Empty;
  } else {
    state_ = State::NonEmpty;
    data_ = str;
  }
}

String::String(std::string&& str) noexcept : data_(std::move(str)) {
  state_ = data_.empty() ? State::Empty : State::NonEmpty;
}

String::String(std::string_view sv) {
  if (sv.empty()) {
    state_ = State::Empty;
  } else {
    state_ = State::NonEmpty;
    data_ = sv;
  }
}

// ---- 拷贝 / 移动构造 ----

String::String(const String& other)
    : state_(other.state_), data_(other.data_) {}

String::String(String&& other) noexcept
    : state_(other.state_), data_(std::move(other.data_)) {
  other.state_ = State::Null;
}

// ---- 析构 ----

String::~String() = default;

// ---- 拷贝 / 移动赋值 ----

String& String::operator=(const String& other) {
  if (this != &other) {
    state_ = other.state_;
    data_ = other.data_;
  }
  return *this;
}

String& String::operator=(String&& other) noexcept {
  if (this != &other) {
    state_ = other.state_;
    data_ = std::move(other.data_);
    other.state_ = State::Null;
  }
  return *this;
}

// ---- 其他赋值 ----

String& String::operator=(const char* str) {
  if (!str) {
    state_ = State::Null;
    data_.clear();
  } else if (str[0] == '\0') {
    state_ = State::Empty;
    data_.clear();
  } else {
    state_ = State::NonEmpty;
    data_ = str;
  }
  return *this;
}

String& String::operator=(const std::string& str) {
  if (str.empty()) {
    state_ = State::Empty;
    data_.clear();
  } else {
    state_ = State::NonEmpty;
    data_ = str;
  }
  return *this;
}

String& String::operator=(std::string&& str) noexcept {
  if (str.empty()) {
    state_ = State::Empty;
    data_.clear();
  } else {
    state_ = State::NonEmpty;
    data_ = std::move(str);
  }
  return *this;
}

String& String::operator=(std::string_view sv) {
  if (sv.empty()) {
    state_ = State::Empty;
    data_.clear();
  } else {
    state_ = State::NonEmpty;
    data_ = sv;
  }
  return *this;
}

String& String::operator=(std::nullptr_t) {
  state_ = State::Null;
  data_.clear();
  return *this;
}

// ---- 交换 ----

void String::swap(String& other) noexcept {
  std::swap(state_, other.state_);
  data_.swap(other.data_);
}

// ---- 状态查询 ----

bool String::IsNull() const {
  return state_ == State::Null;
}

bool String::IsEmpty() const {
  return state_ == State::Empty;
}

bool String::HasContent() const {
  return state_ == State::NonEmpty;
}

bool String::empty() const {
  return state_ != State::NonEmpty;
}

// ---- 获取内容 ----

const std::string& String::GetString() const {
  static const std::string kEmpty;
  return HasContent() ? data_ : kEmpty;
}

const char* String::Utf8Data() const {
  return HasContent() ? data_.c_str() : nullptr;
}

const char* String::data() const {
  return data_.data();
}

const char* String::c_str() const {
  return data_.c_str();
}

size_t String::length() const {
  return data_.length();
}

size_t String::Length() const {
  return data_.length();
}

// ---- 比较 ----

bool String::operator==(const String& other) const {
  if (state_ != other.state_) {
    return false;
  }
  if (state_ != State::NonEmpty) {
    return true;
  }
  return data_ == other.data_;
}

// ---- 字符拼接（复合赋值） ----

void String::UpdateState() {
  state_ = data_.empty() ? State::Empty : State::NonEmpty;
}

String& String::operator+=(const String& other) {
  data_ += other.GetString();
  UpdateState();
  return *this;
}

String& String::operator+=(const char* str) {
  if (str) {
    data_ += str;
  }
  UpdateState();
  return *this;
}

String& String::operator+=(const std::string& str) {
  data_ += str;
  UpdateState();
  return *this;
}

String& String::operator+=(std::string_view sv) {
  data_ += sv;
  UpdateState();
  return *this;
}

String& String::operator+=(char ch) {
  data_ += ch;
  UpdateState();
  return *this;
}

// ---- 字符拼接（+ 返回新对象） ----

String String::operator+(const String& other) const {
  String result = *this;
  result += other;
  return result;
}

String String::operator+(const char* str) const {
  String result = *this;
  result += str;
  return result;
}

String String::operator+(const std::string& str) const {
  String result = *this;
  result += str;
  return result;
}

String String::operator+(std::string_view sv) const {
  String result = *this;
  result += sv;
  return result;
}

String String::operator+(char ch) const {
  String result = *this;
  result += ch;
  return result;
}

// ---- 非成员拼接（左操作数非 String） ----

String operator+(const char* lhs, const String& rhs) {
  String result = lhs;
  result += rhs;
  return result;
}

String operator+(const std::string& lhs, const String& rhs) {
  String result = lhs;
  result += rhs;
  return result;
}

String operator+(std::string_view lhs, const String& rhs) {
  String result = lhs;
  result += rhs;
  return result;
}

String operator+(char lhs, const String& rhs) {
  String result;
  result += lhs;
  result += rhs;
  return result;
}

}  // namespace embd
