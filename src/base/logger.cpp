#include "base/logger.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <filesystem>
#include <format>
#include <fstream>
#include <mutex>
#include <queue>
#include <source_location>
#include <string>
#include <thread>

// #include "mimalloc-new-delete.h"

#ifdef OS_WIN
#include <Windows.h>
#endif

namespace base {

class Logger::Impl {
  struct Info {
    Level level;
    std::string message;
    std::source_location location;
    TimePoint time;
  };

  std::mutex mutex_;
  std::condition_variable cv_;

  Level level_{kInfo};
  std::atomic_bool running_{true};
  std::ofstream file_;
  std::jthread thread_;
  std::queue<Info> queue_;

 public:
  Impl();
  ~Impl();

  void Initialize(const std::string& file, Level level);
  void PushToQueue(
      Level level,
      std::string message,
      const std::source_location& location = std::source_location::current(),
      TimePoint time = std::chrono::system_clock::now());
  void WriteToFile();
};

Logger& Logger::Instance() {
  static Logger logger;
  return logger;
}

void Logger::Initialize(std::string file, const Level level) {
  Logger& logger{Instance()};
  logger.impl_ = PimplWrapper<Impl>{};
  logger.impl_->Initialize(std::move(file), level);
}

void Logger::Log(const Level level,
                 std::string message,
                 const std::source_location& location,
                 const TimePoint time) {
  Logger& logger{Instance()};
  logger.impl_->PushToQueue(level, std::move(message), location, time);
}

Logger::Logger() = default;
Logger::~Logger() = default;

Logger::Impl::Impl() = default;
Logger::Impl::~Impl() {
  running_.store(false, std::memory_order_release);
  cv_.notify_one();

  file_.flush();
  file_.close();
}
void Logger::Impl::Initialize(const std::string& file, const Level level) {
  std::filesystem::create_directories(
      std::filesystem::path{file}.parent_path());
  file_.open(file, std::ios::out | std::ios::app);
  level_ = level;

  thread_ = std::jthread([this] {
#ifdef OS_WIN
    SetThreadDescription(GetCurrentThread(), L"logger server");
#endif
    while (running_.load(std::memory_order_acquire)) {
      {
        std::unique_lock lock{mutex_};
        cv_.wait(lock, [this] {
          return !queue_.empty() || !running_.load(std::memory_order_acquire);
        });
      }

      WriteToFile();
    }

    WriteToFile();
  });
}
void Logger::Impl::PushToQueue(Level level,
                               std::string message,
                               const std::source_location& location,
                               TimePoint time) {
  if (level < level_) {
    return;
  }
  {
    std::lock_guard lock{mutex_};
    queue_.emplace(level, std::move(message), location, std::move(time));
  }
  cv_.notify_one();
}
void Logger::Impl::WriteToFile() {
  static constexpr const char* level_string[]{"DEBUG", "INFO", "WARN", "ERROR",
                                              "FATAL"};
  std::queue<Info> queue;
  {
    std::lock_guard lock{mutex_};
    queue = std::exchange(queue_, {});
  }
  while (!queue.empty()) {
    auto [level, message, location, time]{std::move(queue.front())};
    queue.pop();
    file_ << std::format("{:%Y-%m-%d %H:%M:%S} |{: <6}| {} | {}:{}:{}", time,
                         level_string[static_cast<int>(level)], message,
                         location.file_name(), location.line(),
                         location.function_name())
          << std::endl;
  }
}

}  // namespace base
