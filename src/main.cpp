#include <QApplication>
#include <QThreadPool>

#include "src/gui/QtV8GUI.h"

int main(int argc, char* argv[]) {
  QApplication a{argc, argv};

  QThreadPool* thread_pool{QThreadPool::globalInstance()};
  thread_pool->setMaxThreadCount(5);

  qtv8::QtV8GUI widget;
  widget.show();

  return QApplication::exec();
}
