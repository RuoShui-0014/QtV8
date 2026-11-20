#pragma once

// Ensure winsock2.h is included before winsock.h to avoid redefinition
// conflicts (windows.h pulls in winsock.h unless WIN32_LEAN_AND_MEAN is set,
// and libuv/uv.h later includes winsock2.h).
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <winsock2.h>

#include "v8_embedded/embd_string.h"
#include "v8_embedded/script_wrappable.h"
#include "v8_embedded/wrapper_type_info.h"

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
  embd::String driver_name_;

 public:
  explicit(false) DriverLoader();
  ~DriverLoader() override;

  static DriverLoader* Create();

  explicit operator bool() const { return success_; }

  embd::String Print() { return driver_name_; }
  void Load(const embd::String& driver_name, const embd::String& driver_path);
  void Unload();

  void Trace(cppgc::Visitor* visitor) const override;
};

}  // namespace qtv8
