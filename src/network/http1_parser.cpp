#include "network/http1_parser.h"

#include <llhttp.h>

#include <cctype>
#include <cstdint>
#include <limits>
#include <string>

namespace net {
namespace {

constexpr size_t kMaxHeaderBlockBytes = 256 * 1024;
constexpr size_t kMaxHeaderLineBytes = 64 * 1024;

// 头部行总长度（llhttp 不内置限制，这里在回调里强制）。
constexpr uint64_t kNoContentLength = std::numeric_limits<uint64_t>::max();

bool IEquals(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return false;
  }
  for (size_t i = 0; i < a.size(); ++i) {
    if (std::tolower(static_cast<unsigned char>(a[i])) !=
        std::tolower(static_cast<unsigned char>(b[i]))) {
      return false;
    }
  }
  return true;
}

// 逗号分隔的 token 列表里是否含某个 token（大小写不敏感）。
bool HasToken(std::string_view value, std::string_view token) {
  size_t begin = 0;
  while (begin <= value.size()) {
    size_t comma = value.find(',', begin);
    const size_t end = comma == std::string_view::npos ? value.size() : comma;
    size_t first = begin;
    size_t last = end;
    while (first < last && (value[first] == ' ' || value[first] == '\t')) {
      ++first;
    }
    while (last > first &&
           (value[last - 1] == ' ' || value[last - 1] == '\t')) {
      --last;
    }
    if (IEquals(value.substr(first, last - first), token)) {
      return true;
    }
    if (comma == std::string_view::npos) {
      break;
    }
    begin = comma + 1;
  }
  return false;
}

}  // namespace

// ===========================================================================
// Impl —— llhttp 回调 + 我们自己维护的响应状态
// ===========================================================================
struct Http1Parser::Impl {
  llhttp_t parser{};
  Head head;

  std::string* body_out{nullptr};
  std::string status_text;
  std::string error;

  bool expect_no_body{false};
  bool done{false};
  bool failed{false};
  bool headers_complete{false};
  bool interim{false};
  bool in_trailers{false};
  bool chunked{false};
  bool have_pending_header{false};
  bool upgrade{false};
  bool body_seen{false};
  bool saw_message_begin{false};

  std::string field;
  std::string value;
  size_t line_bytes{0};
  size_t header_bytes{0};

  // --- 回调 ---------------------------------------------------------------
  static Impl* From(llhttp_t* parser) {
    return static_cast<Impl*>(parser->data);
  }

  static int OnMessageBegin(llhttp_t* parser) {
    Impl* impl = From(parser);
    impl->head = Head{};
    impl->status_text.clear();
    impl->field.clear();
    impl->value.clear();
    impl->headers_complete = false;
    impl->interim = false;
    impl->in_trailers = false;
    impl->chunked = false;
    impl->have_pending_header = false;
    impl->body_seen = false;
    impl->saw_message_begin = true;
    impl->line_bytes = 0;
    impl->header_bytes = 0;
    return 0;
  }

  static int OnStatus(llhttp_t* parser, const char* at, size_t length) {
    From(parser)->status_text.append(at, length);
    return 0;
  }

  static int OnHeaderField(llhttp_t* parser, const char* at, size_t length) {
    Impl* impl = From(parser);
    // 防御：正常流程 value_complete 已经落盘；这里兜底处理中间版本 llhttp。
    if (impl->have_pending_header) {
      impl->FlushHeader();
    }
    impl->field.append(at, length);
    impl->line_bytes += length;
    return impl->CheckHeaderLimits();
  }

  static int OnHeaderValue(llhttp_t* parser, const char* at, size_t length) {
    Impl* impl = From(parser);
    // obs-fold：续行以空格/Tab 开头，折叠成单个空格。
    if (!impl->value.empty() && length > 0 && (at[0] == ' ' || at[0] == '\t')) {
      size_t skip = 0;
      while (skip < length && (at[skip] == ' ' || at[skip] == '\t')) {
        ++skip;
      }
      impl->value.push_back(' ');
      impl->value.append(at + skip, length - skip);
      impl->line_bytes += length - skip + 1;
    } else {
      impl->value.append(at, length);
      impl->line_bytes += length;
    }
    impl->have_pending_header = true;
    return impl->CheckHeaderLimits();
  }

  static int OnHeaderValueComplete(llhttp_t* parser) {
    From(parser)->FlushHeader();
    return 0;
  }

  static int OnHeadersComplete(llhttp_t* parser) {
    Impl* impl = From(parser);
    impl->FlushHeader();
    impl->headers_complete = true;
    impl->head.status_code = static_cast<int>(parser->status_code);
    impl->head.status_text = impl->status_text;
    impl->head.http_major = parser->http_major;
    impl->head.http_minor = parser->http_minor;

    // 只支持 HTTP/1.x（llhttp 会接受 HTTP/2.0 语法，这里按客户端语义拒绝）。
    if (parser->http_major != 1) {
      return impl->Fail("不支持的 HTTP 版本");
    }
    if (impl->head.status_code < 100 || impl->head.status_code > 999) {
      return impl->Fail("非法状态码");
    }
    // 101 Switching Protocols 是最终响应（升级），不是可跳过的中间响应。
    if (impl->head.status_code == 101) {
      impl->upgrade = true;
      return 1;
    }
    if (impl->head.status_code / 100 == 1) {
      impl->interim = true;
      return 1;  // 1xx 没有 body，继续解析下一个响应
    }
    if (impl->expect_no_body || impl->head.BodyForbidden()) {
      return 1;  // HEAD / 204 / 304：不读 body
    }
    return 0;
  }

  static int OnBody(llhttp_t* parser, const char* at, size_t length) {
    Impl* impl = From(parser);
    impl->body_seen = true;
    if (impl->body_out != nullptr) {
      impl->body_out->append(at, length);
    }
    return 0;
  }

  static int OnChunkHeader(llhttp_t* parser) {
    Impl* impl = From(parser);
    // 最后一个 chunk（长度 0）之后是 trailer 头部。
    if (parser->content_length == 0) {
      impl->in_trailers = true;
    }
    return 0;
  }

  static int OnMessageComplete(llhttp_t* parser) {
    Impl* impl = From(parser);
    impl->FlushHeader();
    if (impl->interim) {
      // 丢弃中间响应，回到等待状态行。
      impl->head = Head{};
      impl->status_text.clear();
      impl->headers_complete = false;
      impl->in_trailers = false;
      impl->interim = false;
      return 0;
    }
    impl->done = true;
    // 暂停 llhttp，避免它把后续字节当成下一个响应解析。
    return HPE_PAUSED;
  }

  // --- 内部工具 -----------------------------------------------------------
  int CheckHeaderLimits() {
    if (line_bytes > kMaxHeaderLineBytes) {
      return Fail("头部单行超过 64 KiB");
    }
    if (header_bytes + line_bytes > kMaxHeaderBlockBytes) {
      return Fail("响应头总大小超过 256 KiB");
    }
    return 0;
  }

  int Fail(const char* reason) {
    failed = true;
    error = reason;
    llhttp_set_error_reason(&parser, reason);
    return -1;  // HPE_USER
  }

  void FlushHeader() {
    if (!have_pending_header) {
      return;
    }
    header_bytes += field.size() + value.size();
    auto& target = in_trailers ? head.trailers : head.headers;
    target.emplace_back(field, value);
    have_pending_header = false;
    field.clear();
    value.clear();
    line_bytes = 0;
  }

  void SetError(std::string message) {
    failed = true;
    if (error.empty()) {
      error = std::move(message);
    }
  }

  void Init() {
    static const llhttp_settings_t settings = [] {
      llhttp_settings_t value;
      llhttp_settings_init(&value);
      value.on_message_begin = &Impl::OnMessageBegin;
      value.on_status = &Impl::OnStatus;
      value.on_header_field = &Impl::OnHeaderField;
      value.on_header_value = &Impl::OnHeaderValue;
      value.on_header_value_complete = &Impl::OnHeaderValueComplete;
      value.on_headers_complete = &Impl::OnHeadersComplete;
      value.on_body = &Impl::OnBody;
      value.on_message_complete = &Impl::OnMessageComplete;
      value.on_chunk_header = &Impl::OnChunkHeader;
      return value;
    }();
    // 保留 headers/trailers 的 vector 容量（解析器对象池复用时不重新分配）；
    // 只清空内容，不整体赋值为新的 Head。
    head.status_code = 0;
    head.status_text.clear();
    head.http_major = 1;
    head.http_minor = 1;
    head.headers.clear();
    head.trailers.clear();
    status_text.clear();
    error.clear();
    field.clear();
    value.clear();
    body_out = nullptr;
    done = false;
    failed = false;
    headers_complete = false;
    interim = false;
    in_trailers = false;
    chunked = false;
    have_pending_header = false;
    upgrade = false;
    body_seen = false;
    saw_message_begin = false;
    line_bytes = 0;
    header_bytes = 0;
    llhttp_init(&parser, HTTP_RESPONSE, &settings);
    parser.data = this;
    // 浏览器同样接受部分宽松写法；与 llhttp 默认值相比只放开这些：
    //   * 纯 LF 行结束符（部分服务端/代理会发）
    //   * obs-fold 续行（llhttp 默认拒绝）
    llhttp_set_lenient_optional_cr_before_lf(&parser, 1);
    llhttp_set_lenient_headers(&parser, 1);
  }
};

// ===========================================================================
// Http1Parser::Head
// ===========================================================================
std::string_view Http1Parser::Head::Get(std::string_view name) const {
  for (const auto& [key, value] : headers) {
    if (IEquals(key, name)) {
      return value;
    }
  }
  return {};
}

bool Http1Parser::Head::Has(std::string_view name) const {
  for (const auto& [key, value] : headers) {
    if (IEquals(key, name)) {
      return true;
    }
  }
  return false;
}

bool Http1Parser::Head::Chunked() const {
  for (const auto& [key, value] : headers) {
    if (IEquals(key, "transfer-encoding") && HasToken(value, "chunked")) {
      return true;
    }
  }
  return false;
}

bool Http1Parser::Head::HasContentLength() const {
  return Has("content-length");
}

uint64_t Http1Parser::Head::ContentLength() const {
  uint64_t result = kNoContentLength;
  for (const auto& [key, value] : headers) {
    if (!IEquals(key, "content-length")) {
      continue;
    }
    if (value.empty()) {
      return kNoContentLength;
    }
    uint64_t parsed = 0;
    for (char c : value) {
      if (c < '0' || c > '9') {
        return kNoContentLength;
      }
      const uint64_t digit = static_cast<uint64_t>(c - '0');
      if (parsed > (kNoContentLength - digit) / 10) {
        return kNoContentLength;
      }
      parsed = parsed * 10 + digit;
    }
    if (result != kNoContentLength && result != parsed) {
      return kNoContentLength;
    }
    result = parsed;
  }
  return result;
}

bool Http1Parser::Head::ShouldClose() const {
  for (const auto& [key, value] : headers) {
    if (!IEquals(key, "connection")) {
      continue;
    }
    if (HasToken(value, "close")) {
      return true;
    }
    if (HasToken(value, "keep-alive")) {
      return false;
    }
  }
  // HTTP/1.0 默认关闭，除非显式 keep-alive（上面已处理）。
  return http_major == 1 && http_minor == 0;
}

bool Http1Parser::Head::BodyForbidden() const {
  return status_code == 204 || status_code == 304 || status_code == 101;
}

// ===========================================================================
// Http1Parser
// ===========================================================================
Http1Parser::Http1Parser() : impl_(new Impl()) {
  impl_->Init();
}

Http1Parser::Http1Parser(bool expect_no_body) : impl_(new Impl()) {
  impl_->expect_no_body = expect_no_body;
  impl_->Init();
}

Http1Parser::~Http1Parser() {
  delete impl_;
}

void Http1Parser::Reset(bool expect_no_body) {
  impl_->expect_no_body = expect_no_body;
  impl_->Init();
}

bool Http1Parser::Feed(std::string_view data, std::string* body) {
  if (impl_->failed) {
    return false;
  }
  if (impl_->done) {
    return true;  // done 之后的字节忽略
  }
  impl_->body_out = body;
  if (data.empty()) {
    impl_->body_out = nullptr;
    return true;
  }
  if (!impl_->saw_message_begin &&
      (data.front() == '\r' || data.front() == '\n')) {
    impl_->SetError("非法响应：缺少状态行");
    return false;
  }
  const llhttp_errno_t result =
      llhttp_execute(&impl_->parser, data.data(), data.size());
  impl_->body_out = nullptr;
  if (result == HPE_OK || result == HPE_PAUSED ||
      result == HPE_PAUSED_UPGRADE) {
    return true;
  }
  impl_->SetError(std::string(llhttp_errno_name(result)) + ": " +
                  (llhttp_get_error_reason(&impl_->parser) != nullptr
                       ? llhttp_get_error_reason(&impl_->parser)
                       : ""));
  impl_->done = false;
  return false;
}

bool Http1Parser::Finish() {
  if (impl_->failed) {
    return false;
  }
  if (impl_->done) {
    return true;
  }
  const llhttp_errno_t result = llhttp_finish(&impl_->parser);
  if (result == HPE_OK || result == HPE_PAUSED) {
    if (impl_->done) {
      return true;
    }
    impl_->SetError("响应被截断");
    return false;
  }
  impl_->SetError(std::string("响应被截断: ") + llhttp_errno_name(result));
  return false;
}

bool Http1Parser::done() const {
  return impl_->done;
}

Http1Parser::State Http1Parser::state() const {
  if (impl_->failed) {
    return State::kError;
  }
  if (impl_->done) {
    return State::kDone;
  }
  if (!impl_->headers_complete) {
    return State::kHead;
  }
  if (impl_->in_trailers) {
    return State::kTrailers;
  }
  if (impl_->head.Chunked()) {
    return State::kChunkData;
  }
  return State::kBody;
}

const Http1Parser::Head& Http1Parser::head() const {
  return impl_->head;
}

const std::string& Http1Parser::error() const {
  return impl_->error;
}

}  // namespace net
