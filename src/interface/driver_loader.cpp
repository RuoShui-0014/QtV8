#include "interface/driver_loader.h"

#include "v8_embedded/script_wrappable.h"

namespace qtv8 {

void ErrorInfo(const DWORD err) {
  LPVOID lpMsgBuf;
  if (FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER |
                         FORMAT_MESSAGE_FROM_SYSTEM |
                         FORMAT_MESSAGE_IGNORE_INSERTS,
                     nullptr, err, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
                     reinterpret_cast<LPWSTR>(&lpMsgBuf), 0, nullptr) == 0) {
    MessageBoxW(nullptr, L"FormatMessage failed", L"Error", MB_OK);
    return;
  }
  MessageBoxW(nullptr, static_cast<LPCWSTR>(lpMsgBuf), L"Error", MB_OK);
  LocalFree(lpMsgBuf);
}

DriverLoader::DriverLoader()
    : success_{FALSE},
      sc_manage_handle_{nullptr},
      sc_service_handle_{nullptr} {}

DriverLoader::~DriverLoader() {
  Unload();
}

DriverLoader* DriverLoader::Create() {
  return embd::MakeThreadCppgcObject<DriverLoader>();
}

void DriverLoader::Load(const embd::String& driver_name,
                        const embd::String& driver_path) {
  driver_name_ = driver_name;
  // 1.打开服务控制管理器
  sc_manage_handle_ = OpenSCManagerW(nullptr, nullptr, SC_MANAGER_ALL_ACCESS);
  if (!sc_manage_handle_) {
    const DWORD err = GetLastError();
    ErrorInfo(err);
    return;
  }

  // 2.尝试创建服务（如果已存在，会失败）
  sc_service_handle_ = CreateServiceA(
      sc_manage_handle_, driver_name.c_str(), driver_name.c_str(),
      SERVICE_ALL_ACCESS, SERVICE_KERNEL_DRIVER, SERVICE_DEMAND_START,
      SERVICE_ERROR_NORMAL, driver_path.c_str(), nullptr, nullptr, nullptr,
      nullptr, nullptr);
  if (!sc_service_handle_) {
    if (const DWORD err = GetLastError(); err == ERROR_SERVICE_EXISTS) {
      // 3.服务已存在，尝试打开它
      sc_service_handle_ = OpenServiceA(sc_manage_handle_, driver_name.c_str(),
                                        SERVICE_ALL_ACCESS);
      if (!sc_service_handle_) {
        const DWORD err = GetLastError();
        ErrorInfo(err);
        return;
      }
    } else {
      ErrorInfo(err);
      return;
    }
  }

  // 4.启动服务
  if (const BOOL start_result = StartServiceW(sc_service_handle_, 0, nullptr);
      !start_result) {
    if (const DWORD err = GetLastError();
        err != ERROR_SERVICE_ALREADY_RUNNING) {
      ErrorInfo(err);
      return;
    }
  }

  success_ = TRUE;
}

void DriverLoader::Unload() {
  if (sc_service_handle_) {
    SERVICE_STATUS status{};
    BOOL result =
        ControlService(sc_service_handle_, SERVICE_CONTROL_STOP, &status);
    CloseServiceHandle(sc_service_handle_);
    sc_service_handle_ = nullptr;
  }
  if (sc_manage_handle_) {
    CloseServiceHandle(sc_manage_handle_);
    sc_manage_handle_ = nullptr;
  }
}

void DriverLoader::Trace(cppgc::Visitor* visitor) const {
  embd::ScriptWrappable::Trace(visitor);
}

}  // namespace qtv8
