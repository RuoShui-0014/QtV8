#include "bench_mem.h"

#include <windows.h>
#include <psapi.h>

#include <cstdio>

namespace leak {
namespace {

PROCESS_MEMORY_COUNTERS_EX QueryCounters() {
  PROCESS_MEMORY_COUNTERS_EX counters{};
  counters.cb = sizeof(counters);
  GetProcessMemoryInfo(GetCurrentProcess(),
                       reinterpret_cast<PROCESS_MEMORY_COUNTERS*>(&counters),
                       sizeof(counters));
  return counters;
}

}  // namespace

MemUsage ReadMemUsage() {
  const PROCESS_MEMORY_COUNTERS_EX counters = QueryCounters();
  MemUsage usage;
  usage.private_bytes = counters.PrivateUsage;
  usage.working_set = counters.WorkingSetSize;
  usage.pagefile_bytes = counters.PagefileUsage;
  return usage;
}

void PrintMemUsage(const char* tag) {
  const MemUsage usage = ReadMemUsage();
  std::printf(
      "  [%s] mem: private=%.2f MiB working_set=%.2f MiB pagefile=%.2f MiB\n",
      tag, static_cast<double>(usage.private_bytes) / (1024.0 * 1024.0),
      static_cast<double>(usage.working_set) / (1024.0 * 1024.0),
      static_cast<double>(usage.pagefile_bytes) / (1024.0 * 1024.0));
}

}  // namespace leak
