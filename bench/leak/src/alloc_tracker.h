#pragma once

#include <cstdint>

// 轻量级全局 operator new/delete 追踪器（仅用于 bench/leak 测试二进制）。
//
// 原理：替换进程内所有 C++ operator new/delete，在每个块前面放一个 header，
// 用侵入式双向链表记录仍然存活的块；delete 时摘除。项目源码全部静态链接进
// 测试可执行文件，因此 src/network、src/base、src/core_sdk 等模块的 C++ 分配
// 都会被统计到（第三方预编译库中的 malloc 不在统计范围内，见 README）。
//
// 这不是 "找所有泄漏" 的通用工具：它给的是精确的 live block / live bytes
// 计数与分配时的调用栈，用来判断"重复同样的工作后内存是否线性增长"。
namespace leak {

struct Snapshot {
  // 单调递增的分配序号（每个块一个）；可用作基线。
  uint64_t seq{0};
  uint64_t live_blocks{0};
  uint64_t live_bytes{0};
  uint64_t total_allocs{0};
  uint64_t total_frees{0};
};

// 是否记录分配调用栈（默认关闭：开销约 1-2us/次，只在定位阶段开）。
void SetCaptureStacks(bool enable);
bool CaptureStacks();

// 进程启动时安装的追踪器默认启用。
Snapshot GetSnapshot();

// 打印 seq 之后分配、目前仍然存活的块，按调用栈聚合，取前 top_n 个。
// 调用栈只在 SetCaptureStacks(true) 后有意义。
void PrintLeaksSince(uint64_t baseline_seq, int top_n);

// 设置进程退出时泄漏报告的基线（通常是预热完成后的 snapshot.seq）。
void SetExitBaseline(uint64_t baseline_seq);

// 打印一行汇总（供阶段输出使用）。
void PrintSummary(const char* tag, uint64_t baseline_seq);

}  // namespace leak
