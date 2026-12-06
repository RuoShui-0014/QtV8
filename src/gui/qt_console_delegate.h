#pragma once

#include <src/debug/interface-types.h>

#include "dao/base/raw_ptr.h"

namespace qtv8 {

class RunManager;

class QtConsoleDelegate final : public v8::debug::ConsoleDelegate {
 public:
  explicit QtConsoleDelegate(RunManager* runner);
  ~QtConsoleDelegate() override;

  void Assert(const v8::debug::ConsoleCallArguments& args,
              const v8::debug::ConsoleContext&) override;
  void Log(const v8::debug::ConsoleCallArguments& args,
           const v8::debug::ConsoleContext&) override;
  void Clear(const v8::debug::ConsoleCallArguments& args,
             const v8::debug::ConsoleContext& context) override;
  void Error(const v8::debug::ConsoleCallArguments& args,
             const v8::debug::ConsoleContext&) override;
  void Warn(const v8::debug::ConsoleCallArguments& args,
            const v8::debug::ConsoleContext&) override;
  void Info(const v8::debug::ConsoleCallArguments& args,
            const v8::debug::ConsoleContext&) override;
  void Debug(const v8::debug::ConsoleCallArguments& args,
             const v8::debug::ConsoleContext&) override;
  void Profile(const v8::debug::ConsoleCallArguments& args,
               const v8::debug::ConsoleContext& context) override;
  void ProfileEnd(const v8::debug::ConsoleCallArguments& args,
                  const v8::debug::ConsoleContext& context) override;
  void Time(const v8::debug::ConsoleCallArguments& args,
            const v8::debug::ConsoleContext&) override;
  void TimeLog(const v8::debug::ConsoleCallArguments& args,
               const v8::debug::ConsoleContext&) override;
  void TimeEnd(const v8::debug::ConsoleCallArguments& args,
               const v8::debug::ConsoleContext&) override;
  void TimeStamp(const v8::debug::ConsoleCallArguments& args,
                 const v8::debug::ConsoleContext&) override;
  void Trace(const v8::debug::ConsoleCallArguments& args,
             const v8::debug::ConsoleContext&) override;

 private:
  v8::Isolate* isolate_{};
  dao::base::RawPtr<RunManager> run_manager_;
};
}  // namespace qtv8
