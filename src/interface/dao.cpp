#include "src/interface/dao.h"

#include <QString>

#include "src/base/check.h"

#ifdef DEBUG
#include <iostream>
#endif

#include "src/interface/event.h"

namespace qtv8 {

Dao::Dao() {
  DCODE({ std::cout << "Dao::Dao" << std::endl; });
}

Dao::~Dao() {
  DCODE({ std::cout << "Dao::~Dao" << std::endl; });
}

Event* Dao::GetEvent() {
  if (!event_) {
    event_ = embedder::MakeCppgcObject<Event>(v8::Isolate::GetCurrent());
  }
  return event_;
}

void Dao::Trace(cppgc::Visitor* visitor) const {
  DCODE({ std::cout << "Dao::Trace" << std::endl; });
  visitor->Trace(event_);
  ScriptWrappable::Trace(visitor);
}

std::string Dao::Atob(std::string_view src) const {
  const auto decoded{QByteArray::fromBase64Encoding(
      QByteArray::fromRawData(src.data(), static_cast<int>(src.size())))};
  return decoded.decoded.toStdString();
}

std::string Dao::Btoa(std::string_view src) const {
  return QByteArray::fromRawData(src.data(), static_cast<int>(src.size()))
      .toBase64()
      .toStdString();
}

}  // namespace qtv8
