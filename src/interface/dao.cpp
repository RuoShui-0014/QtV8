#include "interface/dao.h"

// #include <QString>

#include "base/check.h"

#ifdef DEBUG
#include <iostream>
#endif

#include "interface/event.h"

namespace qtv8 {

Dao::Dao() {
  DCODE({ std::cout << "Dao::Dao" << std::endl; });
}

Dao::~Dao() {
  DCODE({ std::cout << "Dao::~Dao" << std::endl; });
}

Event* Dao::GetEvent() {
  if (!event_) {
    event_ = embd::MakeThreadCppgcObject<Event>();
  }
  return event_;
}

void Dao::Trace(cppgc::Visitor* visitor) const {
  DCODE({ std::cout << "Dao::Trace" << std::endl; });
  visitor->Trace(event_);
  embd::ScriptWrappable::Trace(visitor);
}

std::string Dao::Atob(const std::string& src) const {
  // const auto decoded{QByteArray::fromBase64Encoding(
  //     QByteArray::fromRawData(src.data(), static_cast<int>(src.size())))};
  // return decoded.decoded.toStdString();
  return "";
}

std::string Dao::Btoa(const std::string& src) const {
  // return QByteArray::fromRawData(src.data(), static_cast<int>(src.size()))
  //     .toBase64()
  //     .toStdString();
  return "";
}

}  // namespace qtv8
