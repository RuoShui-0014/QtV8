#pragma once

#include <QMutex>
#include <QWidget>

class QTimer;

namespace qtv8 {

namespace Ui {
class QtV8GUI;
}

class QtV8Thread;

class LogBuffer {
 public:
  LogBuffer() { buffer.reserve(2000); }

  void push(const QString& msg) {
    QMutexLocker lock(&mutex);
    buffer.push_back(std::move(msg));
  }

  QStringList take() {
    QMutexLocker lock(&mutex);
    QStringList tmp;
    tmp.swap(buffer);
    return tmp;
  }

  void clear() {
    QMutexLocker lock(&mutex);
    buffer.clear();
  }

 private:
  QMutex mutex;
  QStringList buffer;
};

class QtV8GUI : public QWidget {
  Q_OBJECT

 public:
  explicit QtV8GUI(QWidget* parent = nullptr);
  ~QtV8GUI() override;

  Ui::QtV8GUI* GetUI() const;
  void AddLog(const QString& log);
  void StopAllV8Threads() const;

 signals:
  void SignalRunCode(const QString& code);

 public slots:
  void SlotRunCode();
  void SlotClean();
  void SlotDebug() const;
  void SlotShow(const QString& log) const;
  void SlotFlushLogs();

 private:
  std::unique_ptr<Ui::QtV8GUI> ui_;
  std::unique_ptr<QTimer> timer_log_flush_;
  LogBuffer log_buffer_;
  std::unique_ptr<QtV8Thread> v8_thread_;
};

}  // namespace qtv8
