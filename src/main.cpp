#include <windows.h>

#ifdef ENABLE_MINIMALLOC
#include <mimalloc.h>
#endif

#include <spdlog/sinks/rotating_file_sink.h>
#include <spdlog/sinks/stdout_color_sinks.h>
#include <spdlog/spdlog.h>

#include <QApplication>
#include <QThreadPool>

#include "gui/QtV8GUI.h"

int main(int argc, char* argv[]) {
  // 创建日志 sink: 滚动文件 (10MB × 3)
  auto file_sink{std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
      "log/qtv8.log", 1024 * 1024 * 10, 3)};
#ifdef DEBUG
#ifdef OS_WIN
  SetConsoleOutputCP(CP_UTF8);
  SetConsoleCP(CP_UTF8);
#endif
  auto console_sink{std::make_shared<spdlog::sinks::stdout_color_sink_mt>()};
  auto logger{std::make_shared<spdlog::logger>(
      "qtv8", spdlog::sinks_init_list{file_sink, console_sink})};
  logger->flush_on(spdlog::level::trace);
#else
  auto logger{std::make_shared<spdlog::logger>(
      "qtv8", spdlog::sinks_init_list{file_sink})};
  logger->flush_on(spdlog::level::warn);
#endif
  logger->set_pattern("[%Y-%m-%d %H:%M:%S.%e] [%^%l%$] [%s:%#] %v");
  spdlog::set_default_logger(logger);

#ifdef DEBUG
  spdlog::set_level(spdlog::level::trace);
#else
  spdlog::set_level(spdlog::level::info);
#endif

#ifdef ENABLE_MINIMALLOC
#ifdef DEBUG
  mi_option_set(mi_option_show_errors, 1);
  mi_option_set(mi_option_verbose, 1);
#endif
#endif

  QApplication a{argc, argv};
  QApplication::setOrganizationName("QtV8");
  QApplication::setApplicationName("QtV8");

  QThreadPool* thread_pool{QThreadPool::globalInstance()};
  thread_pool->setMaxThreadCount(5);

  qtv8::QtV8GUI widget;
  widget.show();

  return QApplication::exec();
}
