#pragma once

#include <windows.h>

#include "embedder/script_wrappable.h"
#include "embedder/wrapper_type_info.h"

namespace qtv8 {

struct DriverServiceInfo {
  char* driver_path;   // 驱动文件路径
  char* driver_name;   // 驱动服务名称
  char* display_name;  // 驱动服务显示名称
};

class DriverLoader final : public embd::ScriptWrappable {
  DEFINE_WRAPPERTYPEINFO();

  BOOL success_;
  SC_HANDLE sc_manage_handle_;
  SC_HANDLE sc_service_handle_;
  std::string driver_name_;

 public:
  explicit(false) DriverLoader();
  ~DriverLoader() override;

  static DriverLoader* Create();

  explicit operator bool() const { return success_; }

  std::string Print() { return driver_name_; }
  void Load(const std::string& driver_name, const std::string& driver_path);
  void Unload();

  void Trace(cppgc::Visitor* visitor) const override;
};

}  // namespace qtv8
