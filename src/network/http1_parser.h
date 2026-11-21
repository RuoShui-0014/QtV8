#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace net {

// ===========================================================================
// HTTP/1.x 响应解析器（基于 llhttp 增量解析）
// ===========================================================================
//
// 协议解析全部交给 llhttp（xmake 第三方包），本类只做：
//   * 回调解码：状态行/头部/trailer/body 落盘
//   * 响应语义：1xx 自动跳过、HEAD/204/304 无 body、close-delimited 收尾
//   * 安全限制：单行 64 KiB、头部块 256 KiB
// 与 llhttp 默认值的差异：放开纯 LF 行结束符和 obs-fold 续行
// （浏览器同样接受这两种写法）。
//
// 用法：
//   Http1Parser parser;
//   std::string body;
//   while (...) {
//     if (!parser.Feed(chunk, &body)) { /* parser.error() */ }
//   }
//   if (eof) parser.Finish();   // close-delimited 响应靠它收尾
// ===========================================================================
class Http1Parser {
 public:
  struct Head {
    int status_code{0};
    std::string status_text;
    int http_major{1};
    int http_minor{1};
    std::vector<std::pair<std::string, std::string>> headers;
    std::vector<std::pair<std::string, std::string>> trailers;

    // 大小写不敏感地取第一个同名头部的值；不存在返回空。
    [[nodiscard]] std::string_view Get(std::string_view name) const;
    [[nodiscard]] bool Has(std::string_view name) const;
    [[nodiscard]] bool Chunked() const;
    [[nodiscard]] bool HasContentLength() const;
    // Content-Length 的值；不存在 / 非法返回 UINT64_MAX。
    [[nodiscard]] uint64_t ContentLength() const;
    // Connection: close，或者 HTTP/1.0 且没有 keep-alive。
    [[nodiscard]] bool ShouldClose() const;
    // 该响应不允许带 body（204/304 或 HEAD 请求）。
    [[nodiscard]] bool BodyForbidden() const;
  };

  enum class State : uint8_t {
    kHead = 0,
    kBody,
    kChunkSize,
    kChunkData,
    kChunkTerminator,
    kTrailers,
    kDone,
    kError,
  };

  Http1Parser();
  explicit Http1Parser(bool expect_no_body);
  ~Http1Parser();

  Http1Parser(const Http1Parser&) = delete;
  Http1Parser& operator=(const Http1Parser&) = delete;

  void Reset(bool expect_no_body);

  // 喂入原始字节；解析出的 body 追加到 body（可传 nullptr 丢弃）。
  // 返回 false 表示协议错误，细节见 error()。
  bool Feed(std::string_view data, std::string* body);

  // 底层连接已 EOF：close-delimited 响应在此收尾。返回 false 表示响应被截断。
  bool Finish();

  [[nodiscard]] bool done() const;
  [[nodiscard]] State state() const;
  [[nodiscard]] const Head& head() const;
  [[nodiscard]] const std::string& error() const;

 private:
  struct Impl;
  Impl* impl_;
};

}  // namespace net
