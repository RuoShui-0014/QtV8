#pragma once

#include <chrono>
#include <source_location>
#include <string>

#include "base/config.h"
#include "base/pimpl_wrapper.h"

namespace base {

class BASE_EXPORT Logger {
 public:
  Logger(const Logger&) = delete;
  Logger(Logger&&) = delete;
  Logger& operator=(const Logger&) = delete;
  Logger& operator=(Logger&&) = delete;

  enum Level { kDebug, kInfo, kWarn, kError, kFatal };
  static Logger& Instance();
  static void Initialize(std::string file, Level level);

  using TimePoint = std::chrono::system_clock::time_point;
  static void Log(
      Level level,
      std::string message,
      const std::source_location& location = std::source_location::current(),
      TimePoint time = std::chrono::system_clock::now());

 private:
  Logger();
  ~Logger();

  class Impl;
  PimplWrapper<Impl> impl_;
};

#define LOG_DEBUG(msg) \
  DCODE({ base::Logger::Log(base::Logger::kDebug, (msg)); })
#define LOG_INFO(msg) base::Logger::Log(base::Logger::kInfo, (msg));
#define LOG_WARN(msg) base::Logger::Log(base::Logger::kWarn, (msg));
#define LOG_ERROR(msg) base::Logger::Log(base::Logger::kError, (msg));
#define LOG_FATAL(msg) base::Logger::Log(base::Logger::kFatal, (msg));

}  // namespace base
