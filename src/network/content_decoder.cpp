#include "network/content_decoder.h"

#include <brotli/decode.h>
#include <zlib.h>
#include <zstd.h>

#include <cctype>
#include <cstring>
#include <string>

namespace net {
namespace {

enum class Encoding : uint8_t {
  kIdentity = 0,
  kGzip,
  kDeflate,
  kBrotli,
  kZstd,
};

Encoding ParseEncoding(std::string_view value, bool* known) {
  std::string lower;
  lower.reserve(value.size());
  for (char c : value) {
    lower.push_back(
        static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
  }
  // 取最后一个编码（"gzip, br" 这种链式编码只处理最后一段）。
  const size_t comma = lower.rfind(',');
  if (comma != std::string::npos) {
    lower = lower.substr(comma + 1);
  }
  const size_t begin = lower.find_first_not_of(" \t");
  const size_t end = lower.find_last_not_of(" \t");
  lower = begin == std::string::npos ? std::string()
                                     : lower.substr(begin, end - begin + 1);
  *known = true;
  if (lower.empty() || lower == "identity") {
    return Encoding::kIdentity;
  }
  if (lower == "gzip" || lower == "x-gzip") {
    return Encoding::kGzip;
  }
  if (lower == "deflate") {
    return Encoding::kDeflate;
  }
  if (lower == "br") {
    return Encoding::kBrotli;
  }
  if (lower == "zstd") {
    return Encoding::kZstd;
  }
  *known = false;
  return Encoding::kIdentity;
}

}  // namespace

// ===========================================================================
// Impl
// ===========================================================================
struct ContentDecoder::Impl {
  Encoding encoding{Encoding::kIdentity};
  std::string encoding_name;
  z_stream zstream{};
  bool zstream_initialized{false};
  ZSTD_DStream* zstd_stream{nullptr};
  BrotliDecoderState* brotli_stream{nullptr};
  bool brotli_finished{false};

  ~Impl() {
    if (zstream_initialized) {
      inflateEnd(&zstream);
    }
    if (zstd_stream != nullptr) {
      ZSTD_freeDStream(zstd_stream);
    }
    if (brotli_stream != nullptr) {
      BrotliDecoderDestroyInstance(brotli_stream);
    }
  }

  bool DecodeZlib(const char* data,
                  size_t size,
                  std::string* out,
                  std::string* error) {
    zstream.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(data));
    zstream.avail_in = static_cast<uInt>(size);
    char buffer[32768];
    while (zstream.avail_in > 0) {
      zstream.next_out = reinterpret_cast<Bytef*>(buffer);
      zstream.avail_out = sizeof(buffer);
      const int result = inflate(&zstream, Z_NO_FLUSH);
      if (result != Z_OK && result != Z_STREAM_END && result != Z_BUF_ERROR) {
        *error = std::string("zlib 解压失败: ") +
                 (zstream.msg != nullptr ? zstream.msg : "unknown");
        return false;
      }
      const size_t produced = sizeof(buffer) - zstream.avail_out;
      out->append(buffer, produced);
      if (result == Z_STREAM_END) {
        break;
      }
      if (result == Z_BUF_ERROR && produced == 0) {
        break;
      }
    }
    return true;
  }

  bool DecodeBrotli(const char* data,
                    size_t size,
                    std::string* out,
                    std::string* error) {
    const uint8_t* next_in = reinterpret_cast<const uint8_t*>(data);
    size_t available_in = size;
    char buffer[32768];
    for (;;) {
      uint8_t* next_out = reinterpret_cast<uint8_t*>(buffer);
      size_t available_out = sizeof(buffer);
      const BrotliDecoderResult result =
          BrotliDecoderDecompressStream(brotli_stream, &available_in, &next_in,
                                        &available_out, &next_out, nullptr);
      out->append(buffer, sizeof(buffer) - available_out);
      if (result == BROTLI_DECODER_RESULT_SUCCESS) {
        brotli_finished = true;
        return true;
      }
      if (result == BROTLI_DECODER_RESULT_ERROR) {
        *error = "brotli 解压失败";
        return false;
      }
      if (result == BROTLI_DECODER_RESULT_NEEDS_MORE_INPUT) {
        return true;
      }
      // NEEDS_MORE_OUTPUT：继续循环。
    }
  }

  bool DecodeZstd(const char* data,
                  size_t size,
                  std::string* out,
                  std::string* error) {
    ZSTD_inBuffer input{data, size, 0};
    char buffer[32768];
    while (input.pos < input.size) {
      ZSTD_outBuffer output{buffer, sizeof(buffer), 0};
      const size_t result = ZSTD_decompressStream(zstd_stream, &output, &input);
      if (ZSTD_isError(result)) {
        *error = std::string("zstd 解压失败: ") + ZSTD_getErrorName(result);
        return false;
      }
      out->append(buffer, output.pos);
    }
    return true;
  }
};

ContentDecoder::ContentDecoder() : impl_(new Impl()) {}

ContentDecoder::~ContentDecoder() {
  delete impl_;
}

bool ContentDecoder::Init(std::string_view content_encoding,
                          std::string* error) {
  bool known = false;
  impl_->encoding = ParseEncoding(content_encoding, &known);
  impl_->encoding_name.assign(content_encoding);
  if (!known) {
    if (error != nullptr) {
      *error = "不支持的 Content-Encoding: " + std::string(content_encoding);
    }
    return false;
  }
  switch (impl_->encoding) {
    case Encoding::kIdentity:
      return true;
    case Encoding::kGzip:
    case Encoding::kDeflate: {
      std::memset(&impl_->zstream, 0, sizeof(impl_->zstream));
      // 15 + 32：自动识别 gzip 头和 zlib 头。
      const int result = inflateInit2(&impl_->zstream, 15 + 32);
      if (result != Z_OK) {
        if (error != nullptr) {
          *error = "zlib 初始化失败";
        }
        return false;
      }
      impl_->zstream_initialized = true;
      return true;
    }
    case Encoding::kBrotli: {
      impl_->brotli_stream =
          BrotliDecoderCreateInstance(nullptr, nullptr, nullptr);
      if (impl_->brotli_stream == nullptr) {
        if (error != nullptr) {
          *error = "brotli 初始化失败";
        }
        return false;
      }
      return true;
    }
    case Encoding::kZstd: {
      impl_->zstd_stream = ZSTD_createDStream();
      if (impl_->zstd_stream == nullptr) {
        if (error != nullptr) {
          *error = "zstd 初始化失败";
        }
        return false;
      }
      ZSTD_initDStream(impl_->zstd_stream);
      return true;
    }
  }
  return true;
}

bool ContentDecoder::active() const {
  return impl_->encoding != Encoding::kIdentity;
}

std::string_view ContentDecoder::encoding() const {
  return impl_->encoding_name;
}

bool ContentDecoder::Decode(const char* data,
                            size_t size,
                            std::string* out,
                            std::string* error) {
  if (size == 0) {
    return true;
  }
  switch (impl_->encoding) {
    case Encoding::kIdentity:
      out->append(data, size);
      return true;
    case Encoding::kGzip:
    case Encoding::kDeflate:
      return impl_->DecodeZlib(data, size, out, error);
    case Encoding::kBrotli:
      return impl_->DecodeBrotli(data, size, out, error);
    case Encoding::kZstd:
      return impl_->DecodeZstd(data, size, out, error);
  }
  return true;
}

bool ContentDecoder::Finish(std::string* out, std::string* error) {
  if (impl_->encoding == Encoding::kBrotli && impl_->brotli_stream != nullptr &&
      !impl_->brotli_finished) {
    // 数据完整时应已收到 BROTLI_DECODER_RESULT_SUCCESS。
    *error = "brotli 数据不完整";
    return false;
  }
  if (impl_->encoding == Encoding::kGzip ||
      impl_->encoding == Encoding::kDeflate) {
    char buffer[8192];
    for (;;) {
      impl_->zstream.next_in = nullptr;
      impl_->zstream.avail_in = 0;
      impl_->zstream.next_out = reinterpret_cast<Bytef*>(buffer);
      impl_->zstream.avail_out = sizeof(buffer);
      const int result = inflate(&impl_->zstream, Z_FINISH);
      if (result == Z_STREAM_END) {
        out->append(buffer, sizeof(buffer) - impl_->zstream.avail_out);
        break;
      }
      if (result == Z_OK || result == Z_BUF_ERROR) {
        out->append(buffer, sizeof(buffer) - impl_->zstream.avail_out);
        if (impl_->zstream.avail_out == sizeof(buffer)) {
          break;  // 没有更多输出
        }
        continue;
      }
      if (error != nullptr) {
        *error =
            std::string("zlib 收尾失败: ") +
            (impl_->zstream.msg != nullptr ? impl_->zstream.msg : "unknown");
      }
      return false;
    }
  }
  return true;
}

}  // namespace net
