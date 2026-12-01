#pragma once

#include <cstdint>

namespace leak {

struct MemUsage {
  uint64_t private_bytes{0};   // 已提交的私有内存（Commit）
  uint64_t working_set{0};     // 工作集
  uint64_t pagefile_bytes{0};  // 私有提交 + 分页文件
};

MemUsage ReadMemUsage();

// 以 MiB 打印：private / working set。
void PrintMemUsage(const char* tag);

}  // namespace leak
