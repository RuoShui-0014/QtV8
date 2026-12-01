// Demonstrates the QPlainTextEdit append-only growth used by FlushLogs:
// QtV8GUI::FlushLogs() calls logOutput->appendPlainText(...) every 33 ms and
// nothing ever removes blocks, so the QTextDocument grows for the whole
// session. This program appends the same way and samples process memory.
#include <windows.h>
#include <psapi.h>

#include <QApplication>
#include <QPlainTextEdit>
#include <QString>

#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace {

double PrivateMiB() {
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  GetProcessMemoryInfo(GetCurrentProcess(),
                       reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                       sizeof(counters));
  return static_cast<double>(counters.PrivateUsage) / (1024.0 * 1024.0);
}

}  // namespace

int main(int argc, char** argv) {
  QApplication app(argc, argv);

  int max_blocks = 0;
  for (int i = 1; i < argc; ++i) {
    const char* arg = argv[i];
    constexpr const char* kPrefix = "--max-blocks=";
    if (std::strncmp(arg, kPrefix, std::strlen(kPrefix)) == 0) {
      max_blocks = std::atoi(arg + std::strlen(kPrefix));
    }
  }

  QPlainTextEdit edit;
  if (max_blocks > 0) {
    // 与修复后的 QtV8GUI 一致：限制最大 block 数，超出后自动丢弃最旧日志。
    edit.setMaximumBlockCount(max_blocks);
  }
  edit.resize(900, 600);
  edit.show();

  constexpr int kLines = 200000;
  constexpr int kSampleEvery = 20000;
  std::printf("gui-log: appending %d lines to QPlainTextEdit (max_blocks=%d)\n",
              kLines, max_blocks);
  const double baseline = PrivateMiB();
  std::printf("  [start] private=%.2f MiB blocks=%d\n", baseline,
              edit.document()->blockCount());

  for (int i = 1; i <= kLines; ++i) {
    // Same call as FlushLogs(): appendPlainText (never trimmed).
    edit.appendPlainText(QStringLiteral("> console line %1").arg(i));
    if (i % kSampleEvery == 0) {
      std::printf("  [%6d] private=%.2f MiB (+%.2f) blocks=%d\n", i,
                  PrivateMiB(), PrivateMiB() - baseline,
                  edit.document()->blockCount());
      QApplication::processEvents();
    }
  }

  const double final_mib = PrivateMiB();
  std::printf("  [final] private=%.2f MiB (+%.2f) blocks=%d\n", final_mib,
              final_mib - baseline, edit.document()->blockCount());
  std::printf("  average retained per line: %.1f bytes\n",
              (final_mib - baseline) * 1024.0 * 1024.0 /
                  static_cast<double>(kLines));
  return 0;
}
