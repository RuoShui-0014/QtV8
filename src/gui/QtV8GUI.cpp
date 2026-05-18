#include "src/gui/QtV8GUI.h"

#include <QTimer>

#include "src/gui/qt_v8_thread.h"
#include "ui_QtV8GUI.h"

namespace qtv8 {

QtV8GUI::QtV8GUI(QWidget* parent)
    : QWidget{parent},
      ui_{std::make_unique<Ui::QtV8GUI>()},
      timer_log_flush_{std::make_unique<QTimer>(this)} {
  ui_->setupUi(this);
  connect(timer_log_flush_.get(), &QTimer::timeout, this,
          &QtV8GUI::SlotFlushLogs);
  timer_log_flush_->start(33);

  v8_thread_ = std::make_unique<QtV8Thread>(this);
  v8_thread_->start();

  connect(ui_->toolButton_run, &QToolButton::clicked, this,
          &QtV8GUI::SlotRunCode);
  connect(ui_->toolButton_clean, &QToolButton::clicked, this,
          &QtV8GUI::SlotClean);
  connect(ui_->toolButton_debug, &QToolButton::clicked, this,
          &QtV8GUI::SlotDebug);
}

QtV8GUI::~QtV8GUI() {
  StopAllV8Threads();

  disconnect(ui_->toolButton_run, &QToolButton::clicked, this,
             &QtV8GUI::SlotRunCode);
  disconnect(ui_->toolButton_clean, &QToolButton::clicked, this,
             &QtV8GUI::SlotClean);
  disconnect(ui_->toolButton_debug, &QToolButton::clicked, this,
             &QtV8GUI::SlotDebug);

  disconnect(timer_log_flush_.get(), &QTimer::timeout, this,
             &QtV8GUI::SlotFlushLogs);
  timer_log_flush_->stop();
}

Ui::QtV8GUI* QtV8GUI::GetUI() const {
  return ui_.get();
}

void QtV8GUI::AddLog(const QString& log) {
  log_buffer_.push(log);
}

void QtV8GUI::StopAllV8Threads() const {
  v8_thread_->QuitRunner();
}

void QtV8GUI::SlotRunCode() {
  const QString code{ui_->textEdit_code->toPlainText()};
  SignalRunCode(code);
}

void QtV8GUI::SlotClean() {
  log_buffer_.clear();
  ui_->plainTextEdit_log->clear();
}

void QtV8GUI::SlotDebug() const {
  v8_thread_->EnableDebug();
}

void QtV8GUI::SlotShow(const QString& log) const {
  ui_->plainTextEdit_log->appendPlainText(">" + log);
}

void QtV8GUI::SlotFlushLogs() {
  QStringList list{log_buffer_.take()};
  if (list.isEmpty()) {
    return;
  }
  if (list.size() > 2000) {
    list = list.mid(list.size() - 2000);
  }

  ui_->plainTextEdit_log->appendPlainText(list.join("\n"));
}

}  // namespace qtv8
