#pragma once

#include <cstddef>
#include <string>
#include <string_view>

#include "base/config.h"

namespace net {

// ===========================================================================
// 响应体解压（gzip / deflate / zstd）
// ===========================================================================
//
// 处理 Content-Encoding 为单一编码的情况（"gzip" / "deflate" / "br" /
// "zstd"，或空 / "identity"）。
// ===========================================================================
class BASE_EXPORT ContentDecoder {
 public:
  ContentDecoder();
  ~ContentDecoder();

  ContentDecoder(const ContentDecoder&) = delete;
  ContentDecoder& operator=(const ContentDecoder&) = delete;

  // 根据 Content-Encoding 初始化。未知编码返回 false 并置 error。
  bool Init(std::string_view content_encoding, std::string* error);

  [[nodiscard]] bool active() const;
  [[nodiscard]] std::string_view encoding() const;

  // 解压一块数据，追加到 out。
  bool Decode(const char* data,
              size_t size,
              std::string* out,
              std::string* error);

  // 输入结束，冲刷剩余输出。
  bool Finish(std::string* out, std::string* error);

 private:
  struct Impl;
  Impl* impl_;
};

}  // namespace net
