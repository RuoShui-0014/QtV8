#include "gui/QtV8GUI.h"

#include <spdlog/spdlog.h>
#include <v8.h>

#include <QComboBox>
#include <QFile>
#include <QFontDatabase>
#include <QKeySequence>
#include <QMetaObject>
#include <QPointer>
#include <QSettings>
#include <QShortcut>
#include <QTimer>
#include <algorithm>

#include "gui/js_syntax_highlighter.h"
#include "gui/qt_v8_thread.h"
#include "gui/run_manager.h"
#include "module/isolate_handle.h"
#include "ui_QtV8GUI.h"

namespace qtv8 {

namespace {

// 主题定义：显示名称 -> 资源路径（通过 themes.qrc 编译进二进制）
struct ThemeInfo {
  const char* display;
  const char* resource;
};

const ThemeInfo kThemes[] = {
    {"深色 Dark", ":/themes/dark.qss"},
    {"浅色 Light", ":/themes/light.qss"},
    {"Nord 蓝", ":/themes/nord.qss"},
};

constexpr int kThemeCount =
    static_cast<int>(sizeof(kThemes) / sizeof(kThemes[0]));

}  // namespace

QtV8GUI::QtV8GUI(QWidget* parent)
    : QWidget{parent},
      ui_{std::make_unique<Ui::QtV8GUI>()},
      timer_log_flush_{std::make_unique<QTimer>(this)} {
  ui_->setupUi(this);

  // JS 语法高亮（颜色跟随主题）
  js_highlighter_ =
      std::make_unique<JsSyntaxHighlighter>(ui_->codeEditor->document());

  // 主题：填充下拉框并从配置恢复上次选择
  for (const auto& theme : kThemes) {
    ui_->themeCombo->addItem(QString::fromUtf8(theme.display));
  }
  QSettings settings;
  const int saved_theme{settings.value("gui/theme", 0).toInt()};
  ui_->themeCombo->setCurrentIndex(std::clamp(saved_theme, 0, kThemeCount - 1));
  connect(ui_->themeCombo, &QComboBox::currentIndexChanged, this,
          &QtV8GUI::ThemeChanged);
  ApplyTheme(ui_->themeCombo->currentIndex());

  // 代码/日志区域使用等宽字体
  const QFont mono{QFontDatabase::systemFont(QFontDatabase::FixedFont)};
  ui_->codeEditor->setFont(mono);
  ui_->logOutput->setFont(mono);
  ui_->codeEditor->setTabStopDistance(
      ui_->codeEditor->fontMetrics().horizontalAdvance(QChar(' ')) * 4);
  ui_->logOutput->setReadOnly(true);
  // 日志控件只追加不裁剪会让 QTextDocument 随会话无限增长（每个 block 还会
  // 额外保留 undo 命令）。限制最大 block 数：超出后 Qt 自动丢弃最旧的日志，
  // 同时关闭 undo/redo（正好符合日志控件的语义）。
  ui_->logOutput->setMaximumBlockCount(5000);

  // 上下区域初始比例：代码 3 / 日志 2
  ui_->mainSplitter->setStretchFactor(0, 3);
  ui_->mainSplitter->setStretchFactor(1, 2);
  ui_->mainSplitter->setSizes({430, 260});

  ui_->engineLabel->setText(QStringLiteral("V8 %1 · Qt %2")
                                .arg(QLatin1String(v8::V8::GetVersion()),
                                     QLatin1String(QT_VERSION_STR)));

  // 启动时展示一段示例代码
  ui_->codeEditor->setPlainText(
      QStringLiteral("// QtV8 · 内嵌 V8 控制台\n"
                     "debugger\n"
                     "console.log('Hello, QtV8!');\n"
                     "sum = (a, b) => a + b;\n"
                     "console.log('1 + 2 =', sum(1, 2));\n"));

  connect(ui_->btnRun, &QPushButton::clicked, this, &QtV8GUI::RunCode);
  connect(ui_->btnClean, &QPushButton::clicked, this, &QtV8GUI::CleanLogs);
  connect(ui_->btnDebug, &QPushButton::clicked, this, &QtV8GUI ::EnableDebug);

  // Ctrl+Enter 快速运行
  auto* shortcut_enter{
      new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Return), this)};
  connect(shortcut_enter, &QShortcut::activated, this, &QtV8GUI::RunCode);
  auto* shortcut_numpad{
      new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_Enter), this)};
  connect(shortcut_numpad, &QShortcut::activated, this, &QtV8GUI::RunCode);

  connect(timer_log_flush_.get(), &QTimer::timeout, this, &QtV8GUI::FlushLogs);
  timer_log_flush_->start(33);

  v8_thread_ = std::make_unique<QtV8Thread>(this);
  v8_thread_->start();
}

QtV8GUI::~QtV8GUI() {
  StopAllV8Threads();

  disconnect(ui_->btnRun, nullptr, this, nullptr);
  disconnect(ui_->btnClean, nullptr, this, nullptr);
  disconnect(ui_->btnDebug, nullptr, this, nullptr);
  disconnect(ui_->themeCombo, nullptr, this, nullptr);
  disconnect(timer_log_flush_.get(), &QTimer::timeout, this,
             &QtV8GUI::FlushLogs);

  timer_log_flush_->stop();

  // 等待 V8 线程真正退出后再让成员析构：log_buffer_ 的声明顺序在
  // v8_thread_ 之前，如果不在这里 join，log_buffer_ 会先于线程销毁，而
  // 还在执行的脚本里的 console.log 仍会访问它（use-after-free）。
  v8_thread_.reset();
}

Ui::QtV8GUI* QtV8GUI::GetUI() const {
  return ui_.get();
}

void QtV8GUI::AddLog(const QString& log) {
  log_buffer_.push(log);
}

void QtV8GUI::StopAllV8Threads() const {
  v8_thread_->Quit();
}

void QtV8GUI::RunCode() {
  const QString code{ui_->codeEditor->toPlainText()};
  if (code.trimmed().isEmpty()) {
    return;
  }
  v8_thread_->GetRunManager()->RunCode(code);
}

void QtV8GUI::CleanLogs() {
  log_buffer_.clear();
  ui_->logOutput->clear();
}

void QtV8GUI::EnableDebug() {
  auto* run_manager{v8_thread_->GetRunManager()};
  if (run_manager->IsDebuging()) {
    run_manager->DisableDebug();
    ui_->btnDebug->setChecked(false);
    ui_->statusLabel->setText(QStringLiteral("就绪"));
    return;
  }
  run_manager->EnableDebug();
  ui_->btnDebug->setChecked(true);
  ui_->statusLabel->setText(QStringLiteral("调试端口 12345 已开启"));
}

void QtV8GUI::FlushLogs() {
  QStringList list{log_buffer_.take()};
  if (list.isEmpty()) {
    return;
  }
  if (list.size() > 2000) {
    list = list.mid(list.size() - 2000);
  }

  ui_->logOutput->appendPlainText(list.join("\n"));
}

void QtV8GUI::ApplyTheme(int index) {
  if (index < 0 || index >= kThemeCount) {
    return;
  }
  QFile file{QString::fromUtf8(kThemes[index].resource)};
  if (!file.open(QIODevice::ReadOnly)) {
    spdlog::warn("无法加载主题资源: {} ({})", kThemes[index].resource,
                 file.errorString().toStdString());
    return;
  }
  setStyleSheet(QString::fromUtf8(file.readAll()));
  if (js_highlighter_) {
    js_highlighter_->SetTheme(index);
  }
  spdlog::info("已应用主题: {}", kThemes[index].display);
}

void QtV8GUI::ThemeChanged(int index) {
  ApplyTheme(index);
  QSettings settings;
  settings.setValue("gui/theme", index);
}

void QtV8GUI::SetRunningState(bool running) {
  if (running) {
    ui_->statusDot->setStyleSheet(QStringLiteral("color:#f9e2af;"));
    ui_->statusLabel->setText(QStringLiteral("运行中…"));
  } else {
    ui_->statusDot->setStyleSheet(QStringLiteral("color:#a6e3a1;"));
    ui_->statusLabel->setText(QStringLiteral("就绪"));
  }
}

}  // namespace qtv8
