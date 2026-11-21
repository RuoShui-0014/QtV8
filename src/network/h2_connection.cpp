#include "network/h2_connection.h"

#include <nghttp2/nghttp2.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

#include "base/hash_map.h"

namespace net {
namespace {

constexpr size_t kMaxHeaderBlockBytes = 256 * 1024;

std::string NvString(const uint8_t* data, size_t size) {
  return std::string(reinterpret_cast<const char*>(data), size);
}

}  // namespace

// ===========================================================================
// Impl —— nghttp2 客户端会话 + 流表
// ===========================================================================
struct H2Connection::Impl {
  struct StreamState {
    int32_t id{0};
    StreamCallbacks callbacks;
    ResponseStartInfo info;
    std::vector<std::pair<std::string, std::string>> pending_headers;
    std::string body;
    size_t body_offset{0};
    size_t header_bytes{0};
    bool headers_delivered{false};
    bool finished{false};
  };

  WriteCallback write;
  H2Fingerprint fingerprint;
  nghttp2_session* session{nullptr};
  base::FlatHashMap<int32_t, std::shared_ptr<StreamState>> streams;
  std::string error;
  bool started{false};
  bool closed{false};
  bool goaway{false};

  Impl(WriteCallback callback, const H2Fingerprint& fp)
      : write(std::move(callback)), fingerprint(fp) {}

  ~Impl() {
    if (session != nullptr) {
      nghttp2_session_del(session);
      session = nullptr;
    }
  }

  StreamState* Find(int32_t stream_id) {
    auto it = streams.find(stream_id);
    return it == streams.end() ? nullptr : it->second.get();
  }

  void SetError(std::string message) {
    if (error.empty()) {
      error = std::move(message);
    }
  }

  // 让 nghttp2 把待发帧编码出来，合并成一次 transport 写。
  bool Flush() {
    if (session == nullptr || closed) {
      return true;
    }
    std::string batch;
    const uint8_t* data = nullptr;
    for (;;) {
      const nghttp2_ssize size = nghttp2_session_mem_send2(session, &data);
      if (size < 0) {
        SetError(std::string("HTTP/2 发送失败: ") +
                 nghttp2_strerror(static_cast<int>(size)));
        return false;
      }
      if (size == 0) {
        break;
      }
      batch.append(reinterpret_cast<const char*>(data),
                   static_cast<size_t>(size));
      if (batch.size() >= (1u << 20)) {
        if (!WriteBatch(&batch)) {
          return false;
        }
      }
    }
    return WriteBatch(&batch);
  }

  bool WriteBatch(std::string* batch) {
    if (batch->empty()) {
      return true;
    }
    if (!write || !write(batch->data(), batch->size())) {
      SetError("HTTP/2 数据发送失败");
      return false;
    }
    batch->clear();
    return true;
  }

  // 失败后不立即销毁 session（可能还在 nghttp2 回调栈里），由 Shutdown/析构
  // 负责释放；这里只把状态和所有在途流结束掉。
  void Fail(const std::string& reason) {
    if (closed) {
      return;
    }
    closed = true;
    SetError(reason);
    FailStreams(error);
  }

  void FailStreams(const std::string& reason) {
    auto pending = std::move(streams);
    streams.clear();
    for (auto& [id, stream] : pending) {
      if (stream->finished) {
        continue;
      }
      stream->finished = true;
      stream->callbacks.on_headers = nullptr;
      stream->callbacks.on_data = nullptr;
      auto complete = std::move(stream->callbacks.on_complete);
      stream->callbacks.on_complete = nullptr;
      if (complete) {
        complete(-1, reason);
      }
    }
  }

  // --- nghttp2 回调 -------------------------------------------------------
  static int OnHeader(nghttp2_session* /*session*/,
                      const nghttp2_frame* frame,
                      const uint8_t* name,
                      size_t namelen,
                      const uint8_t* value,
                      size_t valuelen,
                      uint8_t /*flags*/,
                      void* user_data) {
    if (frame->hd.type != NGHTTP2_HEADERS) {
      return 0;  // 只处理响应头；trailer 由 headers_delivered 过滤
    }
    auto* impl = static_cast<Impl*>(user_data);
    StreamState* stream = impl->Find(frame->hd.stream_id);
    if (stream == nullptr || stream->finished || stream->headers_delivered) {
      return 0;
    }
    stream->header_bytes += namelen + valuelen;
    if (stream->header_bytes > kMaxHeaderBlockBytes) {
      return NGHTTP2_ERR_TEMPORAL_CALLBACK_FAILURE;
    }
    stream->pending_headers.emplace_back(NvString(name, namelen),
                                         NvString(value, valuelen));
    return 0;
  }

  static int OnFrameRecv(nghttp2_session* /*session*/,
                         const nghttp2_frame* frame,
                         void* user_data) {
    auto* impl = static_cast<Impl*>(user_data);
    if (frame->hd.type == NGHTTP2_GOAWAY) {
      impl->goaway = true;
      return 0;
    }
    if (frame->hd.type != NGHTTP2_HEADERS) {
      return 0;
    }
    StreamState* stream = impl->Find(frame->hd.stream_id);
    if (stream == nullptr || stream->finished || stream->headers_delivered) {
      return 0;
    }

    ResponseStartInfo info;
    for (auto& [name, value] : stream->pending_headers) {
      if (name == ":status") {
        info.status_code = std::atoi(value.c_str());
      } else if (!name.empty() && name.front() == ':') {
        continue;  // 其它伪头（:version 等）不透出
      } else {
        info.headers.emplace_back(std::move(name), std::move(value));
      }
    }
    stream->pending_headers.clear();
    stream->header_bytes = 0;
    // 1xx（100 Continue / 103 Early Hints）是临时响应，后面还会有一个最终
    // HEADERS；不能把 stream 标记成已交付，也不能透传给上层。
    if (info.status_code >= 100 && info.status_code < 200 &&
        info.status_code != 101) {
      return 0;
    }
    stream->headers_delivered = true;
    stream->info = std::move(info);
    if (stream->callbacks.on_headers) {
      stream->callbacks.on_headers(stream->info);
    }
    return 0;
  }

  static int OnDataChunk(nghttp2_session* /*session*/,
                         uint8_t /*flags*/,
                         int32_t stream_id,
                         const uint8_t* data,
                         size_t len,
                         void* user_data) {
    auto* impl = static_cast<Impl*>(user_data);
    StreamState* stream = impl->Find(stream_id);
    if (stream == nullptr || stream->finished) {
      return 0;
    }
    if (stream->callbacks.on_data) {
      stream->callbacks.on_data(reinterpret_cast<const char*>(data), len);
    }
    return 0;
  }

  static int OnStreamClose(nghttp2_session* /*session*/,
                           int32_t stream_id,
                           uint32_t error_code,
                           void* user_data) {
    auto* impl = static_cast<Impl*>(user_data);
    auto it = impl->streams.find(stream_id);
    if (it == impl->streams.end()) {
      return 0;
    }
    auto stream = std::move(it->second);
    impl->streams.erase(it);
    if (stream->finished) {
      return 0;
    }
    stream->finished = true;
    stream->callbacks.on_headers = nullptr;
    stream->callbacks.on_data = nullptr;
    auto complete = std::move(stream->callbacks.on_complete);
    stream->callbacks.on_complete = nullptr;
    if (!complete) {
      return 0;
    }
    if (!stream->headers_delivered) {
      complete(-1, "HTTP/2 响应缺少最终响应头");
      return 0;
    }
    if (error_code == NGHTTP2_NO_ERROR) {
      complete(0, std::string());
    } else {
      complete(
          static_cast<int>(error_code),
          std::string("HTTP/2 流错误: ") + nghttp2_http2_strerror(error_code));
    }
    return 0;
  }

  // 请求体读取：nghttp2 按流量控制窗口来取数据。
  static nghttp2_ssize ReadBody(nghttp2_session* /*session*/,
                                int32_t /*stream_id*/,
                                uint8_t* buffer,
                                size_t length,
                                uint32_t* data_flags,
                                nghttp2_data_source* source,
                                void* /*user_data*/) {
    auto* stream = static_cast<StreamState*>(source->ptr);
    const size_t remaining = stream->body.size() - stream->body_offset;
    const size_t count = std::min(length, remaining);
    if (count > 0) {
      std::memcpy(buffer, stream->body.data() + stream->body_offset, count);
      stream->body_offset += count;
    }
    if (stream->body_offset >= stream->body.size()) {
      *data_flags |= NGHTTP2_DATA_FLAG_EOF;
    }
    return static_cast<nghttp2_ssize>(count);
  }

  static void AddField(std::vector<std::pair<std::string, std::string>>* fields,
                       const char* name,
                       const std::string& value) {
    fields->emplace_back(name, value);
  }

  bool Start(std::string* out_error) {
    if (started) {
      if (out_error != nullptr) {
        *out_error = "HTTP/2 连接已经启动";
      }
      return false;
    }
    nghttp2_session_callbacks* callbacks = nullptr;
    if (nghttp2_session_callbacks_new(&callbacks) != 0) {
      SetError("nghttp2 回调初始化失败");
      goto failed;
    }
    nghttp2_session_callbacks_set_on_header_callback(callbacks,
                                                     &Impl::OnHeader);
    nghttp2_session_callbacks_set_on_frame_recv_callback(callbacks,
                                                         &Impl::OnFrameRecv);
    nghttp2_session_callbacks_set_on_data_chunk_recv_callback(
        callbacks, &Impl::OnDataChunk);
    nghttp2_session_callbacks_set_on_stream_close_callback(
        callbacks, &Impl::OnStreamClose);
    if (nghttp2_session_client_new(&session, callbacks, this) != 0) {
      nghttp2_session_callbacks_del(callbacks);
      SetError("nghttp2 会话初始化失败");
      goto failed;
    }
    nghttp2_session_callbacks_del(callbacks);

    {
      std::vector<nghttp2_settings_entry> entries;
      entries.reserve(fingerprint.settings.size());
      for (const auto& [id, value] : fingerprint.settings) {
        entries.push_back(nghttp2_settings_entry{id, value});
      }
      const int result = entries.empty() ? 0
                                         : nghttp2_submit_settings(
                                               session, NGHTTP2_FLAG_NONE,
                                               entries.data(), entries.size());
      if (result != 0) {
        SetError(std::string("nghttp2 SETTINGS 提交失败: ") +
                 nghttp2_strerror(result));
        goto failed;
      }
    }
    if (fingerprint.connection_window_update > 0) {
      const int result = nghttp2_submit_window_update(
          session, NGHTTP2_FLAG_NONE, 0,
          static_cast<int32_t>(std::min<uint32_t>(
              fingerprint.connection_window_update, 0x7fffffffu)));
      if (result != 0) {
        SetError(std::string("nghttp2 WINDOW_UPDATE 提交失败: ") +
                 nghttp2_strerror(result));
        goto failed;
      }
    }
    started = true;
    if (!Flush()) {
      goto failed;
    }
    return true;

  failed:
    if (out_error != nullptr) {
      *out_error = error.empty() ? "HTTP/2 连接初始化失败" : error;
    }
    return false;
  }

  uint32_t SendRequest(const H2Request& request,
                       StreamCallbacks callbacks,
                       std::string* out_error) {
    if (session == nullptr || !started || closed) {
      if (out_error != nullptr) {
        *out_error = error.empty() ? "HTTP/2 连接不可用" : error;
      }
      return 0;
    }

    auto stream = std::make_shared<StreamState>();
    stream->callbacks = std::move(callbacks);
    stream->body = request.body;

    std::vector<std::pair<std::string, std::string>> fields;
    fields.reserve(4 + request.headers.size());
    std::vector<char> order = fingerprint.pseudo_header_order;
    bool has_method = false;
    bool has_authority = false;
    bool has_scheme = false;
    bool has_path = false;
    for (char item : order) {
      switch (item) {
        case 'm':
          AddField(&fields, ":method", request.method);
          has_method = true;
          break;
        case 'a':
          AddField(&fields, ":authority", request.authority);
          has_authority = true;
          break;
        case 's':
          AddField(&fields, ":scheme", request.scheme);
          has_scheme = true;
          break;
        case 'p':
          AddField(&fields, ":path", request.path);
          has_path = true;
          break;
        default:
          break;
      }
    }
    if (!has_method) {
      AddField(&fields, ":method", request.method);
    }
    if (!has_authority) {
      AddField(&fields, ":authority", request.authority);
    }
    if (!has_scheme) {
      AddField(&fields, ":scheme", request.scheme);
    }
    if (!has_path) {
      AddField(&fields, ":path", request.path);
    }
    for (const auto& [name, value] : request.headers) {
      fields.emplace_back(name, value);
    }

    std::vector<nghttp2_nv> nva;
    nva.reserve(fields.size());
    for (auto& [name, value] : fields) {
      nghttp2_nv item{};
      item.name = reinterpret_cast<uint8_t*>(name.data());
      item.value = reinterpret_cast<uint8_t*>(value.data());
      item.namelen = name.size();
      item.valuelen = value.size();
      item.flags = NGHTTP2_NV_FLAG_NONE;
      nva.push_back(item);
    }

    nghttp2_data_provider2 provider{};
    provider.source.ptr = stream.get();
    provider.read_callback = &Impl::ReadBody;
    const bool has_body = !request.body.empty();
    const int32_t stream_id =
        nghttp2_submit_request2(session, nullptr, nva.data(), nva.size(),
                                has_body ? &provider : nullptr, nullptr);
    if (stream_id < 0) {
      if (out_error != nullptr) {
        *out_error =
            std::string("nghttp2 请求提交失败: ") + nghttp2_strerror(stream_id);
      }
      return 0;
    }
    stream->id = stream_id;
    streams.emplace(stream_id, std::move(stream));
    if (!Flush()) {
      if (out_error != nullptr) {
        *out_error = error;
      }
      return 0;
    }
    return static_cast<uint32_t>(stream_id);
  }

  void CancelStream(uint32_t stream_id) {
    auto it = streams.find(static_cast<int32_t>(stream_id));
    if (it == streams.end()) {
      return;
    }
    auto& stream = it->second;
    if (stream->finished) {
      return;
    }
    stream->finished = true;
    stream->body.clear();
    stream->callbacks.on_headers = nullptr;
    stream->callbacks.on_data = nullptr;
    stream->callbacks.on_complete = nullptr;
    if (session == nullptr) {
      return;
    }
    nghttp2_submit_rst_stream(session, NGHTTP2_FLAG_NONE,
                              static_cast<int32_t>(stream_id), NGHTTP2_CANCEL);
    Flush();
  }

  void Shutdown(const std::string& reason) {
    if (closed && session == nullptr) {
      return;
    }
    closed = true;
    goaway = true;
    SetError(reason.empty() ? "HTTP/2 连接已关闭" : reason);
    nghttp2_session* old = session;
    session = nullptr;
    FailStreams(error);
    if (old != nullptr) {
      nghttp2_session_del(old);
    }
  }

  void OnData(const char* data, size_t size) {
    if (session == nullptr || closed || size == 0) {
      return;
    }
    const nghttp2_ssize consumed = nghttp2_session_mem_recv2(
        session, reinterpret_cast<const uint8_t*>(data), size);
    if (consumed < 0) {
      Fail(std::string("HTTP/2 解析失败: ") +
           nghttp2_strerror(static_cast<int>(consumed)));
      return;
    }
    if (!Flush()) {
      Fail(error);
      return;
    }
    if (nghttp2_session_want_read(session) == 0 &&
        nghttp2_session_want_write(session) == 0) {
      Fail(goaway ? "服务端关闭了 HTTP/2 连接" : "HTTP/2 连接已结束");
    }
  }

  size_t ActiveStreams() const {
    size_t count = 0;
    for (const auto& [id, stream] : streams) {
      if (!stream->finished) {
        ++count;
      }
    }
    return count;
  }
};

// ===========================================================================
// H2Connection
// ===========================================================================
H2Connection::H2Connection(WriteCallback write,
                           const H2Fingerprint& fingerprint)
    : impl_(std::make_unique<Impl>(std::move(write), fingerprint)) {}

H2Connection::~H2Connection() {
  if (impl_ != nullptr) {
    impl_->Shutdown("HTTP/2 连接销毁");
  }
}

bool H2Connection::Start(std::string* error) {
  return impl_->Start(error);
}

uint32_t H2Connection::SendRequest(const H2Request& request,
                                   StreamCallbacks callbacks,
                                   std::string* error) {
  return impl_->SendRequest(request, std::move(callbacks), error);
}

void H2Connection::CancelStream(uint32_t stream_id) {
  impl_->CancelStream(stream_id);
}

void H2Connection::Shutdown(const std::string& reason) {
  impl_->Shutdown(reason);
}

void H2Connection::OnData(const char* data, size_t size) {
  impl_->OnData(data, size);
}

bool H2Connection::started() const {
  return impl_->started;
}

bool H2Connection::usable() const {
  return impl_->session != nullptr && impl_->started && !impl_->closed &&
         !impl_->goaway;
}

size_t H2Connection::active_streams() const {
  return impl_->ActiveStreams();
}

const H2Fingerprint& H2Connection::fingerprint() const {
  return impl_->fingerprint;
}

const std::string& H2Connection::error() const {
  return impl_->error;
}

}  // namespace net
