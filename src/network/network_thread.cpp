#include "network/network_thread.h"

#include <uv.h>

#include <atomic>
#include <mutex>
#include <thread>
#include <unordered_set>
#include <utility>
#include <vector>

#include "base/hash_map.h"

namespace net {
namespace {

// uv_timer_t 的堆包装：句柄自销毁，任务随句柄一起释放。
struct DelayedTask {
  uv_timer_t handle{};
  uint64_t id{0};
  uint64_t delay_ms{0};
  NetworkThread::Task task;
  bool closing{false};
};

void DeleteDelayedTask(uv_handle_t* handle) {
  delete static_cast<DelayedTask*>(handle->data);
}

}  // namespace

// ===========================================================================
// Impl
// ===========================================================================
// 分片任务队列：32 线程并发时避免全部抢同一把锁。
constexpr size_t kTaskShards = 16;

struct TaskShard {
  std::mutex mutex;
  std::vector<NetworkThread::Task> tasks;
};

struct NetworkThread::Impl {
  uv_loop_t loop{};
  uv_async_t async{};
  std::thread thread;
  std::atomic<std::thread::id> thread_id{};

  TaskShard shards[kTaskShards];
  // 待执行任务数（用于循环线程退出 uv_run 前做短暂自适应自旋）。
  std::atomic<uint32_t> pending_tasks{0};
  // true 表示已经有一个 uv_async 在途，用于合并唤醒（批量唤醒）。
  std::atomic<bool> wake_pending{false};

  // 定时器相关的低频状态单独一把锁，避免和任务队列竞争。
  mutable std::mutex timer_mutex;
  std::vector<DelayedTask*> pending_timers;
  base::FlatHashMap<uint64_t, DelayedTask*> armed_timers;
  std::unordered_set<uint64_t> canceled_timers;
  uint64_t next_timer_id{1};

  std::atomic<bool> running{false};
  std::atomic<bool> stop_requested{false};

  static void OnAsync(uv_async_t* handle) {
    auto* impl = static_cast<Impl*>(handle->data);
    impl->wake_pending.store(false, std::memory_order_release);
    impl->Drain();
  }

  static void OnTimer(uv_timer_t* handle) {
    auto* delayed = static_cast<DelayedTask*>(handle->data);
    auto* impl = static_cast<Impl*>(handle->loop->data);
    Task task;
    {
      std::lock_guard<std::mutex> lock(impl->timer_mutex);
      impl->armed_timers.erase(delayed->id);
      task = std::move(delayed->task);
    }
    delayed->closing = true;
    uv_close(reinterpret_cast<uv_handle_t*>(handle), DeleteDelayedTask);
    if (task) {
      task();
    }
  }

  // 在循环线程上执行所有排队任务并处理新增定时器。
  void Drain() {
    // 先武装新的延时任务（低频，使用独立的 timer_mutex）。
    std::vector<DelayedTask*> new_timers;
    {
      std::lock_guard<std::mutex> lock(timer_mutex);
      new_timers.swap(pending_timers);
    }
    for (DelayedTask* delayed : new_timers) {
      bool canceled = false;
      {
        std::lock_guard<std::mutex> lock(timer_mutex);
        canceled = canceled_timers.erase(delayed->id) > 0;
        if (!canceled) {
          armed_timers[delayed->id] = delayed;
        }
      }
      if (canceled) {
        delete delayed;
        continue;
      }
      uv_timer_init(&loop, &delayed->handle);
      delayed->handle.data = delayed;
      uv_timer_start(&delayed->handle, OnTimer, delayed->delay_ms, 0);
    }

    for (;;) {
      // 交换每个分片的任务列表，锁只覆盖 swap，执行时不持锁。
      std::vector<Task> ready[kTaskShards];
      size_t total = 0;
      for (size_t i = 0; i < kTaskShards; ++i) {
        std::lock_guard<std::mutex> lock(shards[i].mutex);
        ready[i].swap(shards[i].tasks);
        total += ready[i].size();
      }
      if (total != 0) {
        pending_tasks.fetch_sub(static_cast<uint32_t>(total),
                                std::memory_order_acq_rel);
      }
      for (size_t i = 0; i < kTaskShards; ++i) {
        for (Task& task : ready[i]) {
          if (task) {
            task();
          }
        }
        ready[i].clear();
      }

      if (stop_requested.load(std::memory_order_acquire)) {
        running.store(false, std::memory_order_release);
        uv_stop(&loop);
        return;
      }

      // 只把「执行期间新入队」的任务连续处理掉；不在这里自旋——自旋会
      // 阻塞 libuv 的读事件，反而拉高响应延迟。
      if (pending_tasks.load(std::memory_order_acquire) == 0) {
        return;
      }
    }
  }

  void Run() {
    uv_run(&loop, UV_RUN_DEFAULT);

    // 先关掉尚未触发的定时器（带自销毁回调），再关闭其它残留句柄。
    std::vector<DelayedTask*> armed;
    {
      std::lock_guard<std::mutex> lock(timer_mutex);
      for (auto& [id, delayed] : armed_timers) {
        armed.push_back(delayed);
      }
      armed_timers.clear();
    }
    for (DelayedTask* delayed : armed) {
      if (!delayed->closing) {
        delayed->closing = true;
        uv_close(reinterpret_cast<uv_handle_t*>(&delayed->handle),
                 DeleteDelayedTask);
      }
    }
    uv_walk(
        &loop,
        [](uv_handle_t* handle, void* arg) {
          if (!uv_is_closing(handle)) {
            uv_close(handle, nullptr);
          }
        },
        nullptr);
    while (uv_run(&loop, UV_RUN_NOWAIT) != 0) {
    }
    uv_loop_close(&loop);

    // 未武装的定时器与剩余任务直接释放。
    std::vector<DelayedTask*> leftovers;
    {
      std::lock_guard<std::mutex> lock(timer_mutex);
      leftovers.swap(pending_timers);
    }
    for (DelayedTask* delayed : leftovers) {
      delete delayed;
    }
    thread_id.store(std::thread::id{}, std::memory_order_release);
  }

  // 调用方已持有任一分片锁时使用（避免再取锁）。
  void WakeLockedHeld() { Wake(); }

  void Wake() {
    if (!running.load(std::memory_order_acquire)) {
      return;
    }
    if (wake_pending.exchange(true, std::memory_order_acq_rel)) {
      return;  // 已经有在途唤醒，合并掉。
    }
    if (uv_is_closing(reinterpret_cast<uv_handle_t*>(&async))) {
      wake_pending.store(false, std::memory_order_release);
      return;
    }
    uv_async_send(&async);
  }
};

// ===========================================================================
// NetworkThread
// ===========================================================================
NetworkThread::NetworkThread() : impl_(std::make_unique<Impl>()) {}

NetworkThread::~NetworkThread() {
  Stop();
}

bool NetworkThread::Start() {
  Impl& impl = *impl_;
  if (impl.running.load(std::memory_order_acquire)) {
    return true;
  }
  if (impl.thread.joinable()) {
    return false;
  }
  if (uv_loop_init(&impl.loop) != 0) {
    return false;
  }
  impl.loop.data = &impl;
  if (uv_async_init(&impl.loop, &impl.async, Impl::OnAsync) != 0) {
    uv_loop_close(&impl.loop);
    return false;
  }
  impl.async.data = &impl;
  impl.stop_requested.store(false, std::memory_order_release);
  impl.running.store(true, std::memory_order_release);
  impl.thread = std::thread([&impl]() { impl.Run(); });
  impl.thread_id.store(impl.thread.get_id(), std::memory_order_release);
  return true;
}

void NetworkThread::Stop() {
  Impl& impl = *impl_;
  if (!impl.running.load(std::memory_order_acquire)) {
    if (impl.thread.joinable() &&
        impl.thread.get_id() != std::this_thread::get_id()) {
      impl.thread.join();
    }
    return;
  }

  impl.stop_requested.store(true, std::memory_order_release);
  if (impl.thread.get_id() == std::this_thread::get_id()) {
    // 在循环线程内调用：直接让循环退出，由析构方 join。
    uv_stop(&impl.loop);
    return;
  }
  impl.Wake();
  if (impl.thread.joinable()) {
    impl.thread.join();
  }
}

bool NetworkThread::IsRunning() const {
  return impl_->running.load(std::memory_order_acquire);
}

bool NetworkThread::IsCurrentThread() const {
  // Impl 内联实现无法直接访问，这里做一次比较。
  return impl_->thread_id.load(std::memory_order_acquire) ==
         std::this_thread::get_id();
}

void NetworkThread::PostTask(Task task) {
  if (!task) {
    return;
  }
  Impl& impl = *impl_;
  // 每个线程固定一个分片，避免 thread_local 计数器与全局取模。
  static thread_local size_t shard = [] {
    static std::atomic<size_t> next{0};
    return next.fetch_add(1, std::memory_order_relaxed) % kTaskShards;
  }();
  {
    std::lock_guard<std::mutex> lock(impl.shards[shard].mutex);
    if (!impl.running.load(std::memory_order_acquire)) {
      return;
    }
    // 计数必须在持锁时先加：消费者按 swap 出来的数量减，避免下溢。
    impl.pending_tasks.fetch_add(1, std::memory_order_relaxed);
    impl.shards[shard].tasks.push_back(std::move(task));
  }
  impl.Wake();
}

NetworkThread::TaskId NetworkThread::PostDelayedTask(Task task,
                                                     uint64_t delay_ms) {
  if (!task) {
    return 0;
  }
  Impl& impl = *impl_;
  auto* delayed = new DelayedTask();
  uint64_t id = 0;
  {
    std::lock_guard<std::mutex> lock(impl.timer_mutex);
    if (!impl.running.load(std::memory_order_acquire)) {
      delete delayed;
      return 0;
    }
    id = impl.next_timer_id++;
    delayed->id = id;
    delayed->delay_ms = delay_ms;
    delayed->task = std::move(task);
    impl.pending_timers.push_back(delayed);
  }
  impl.Wake();
  return id;
}

void NetworkThread::CancelDelayedTask(TaskId id) {
  if (id == 0) {
    return;
  }
  Impl& impl = *impl_;
  bool posted = false;
  {
    std::lock_guard<std::mutex> lock(impl.timer_mutex);
    auto armed = impl.armed_timers.find(id);
    if (armed == impl.armed_timers.end()) {
      // 可能还没武装，交给 Drain() 丢弃。
      impl.canceled_timers.insert(id);
      return;
    }
    DelayedTask* delayed = armed->second;
    impl.armed_timers.erase(armed);
    if (delayed->closing) {
      return;
    }
    delayed->closing = true;
    delayed->task = nullptr;
    // uv_close 必须在循环线程上执行。
    std::lock_guard<std::mutex> shard_lock(impl.shards[0].mutex);
    impl.pending_tasks.fetch_add(1, std::memory_order_relaxed);
    impl.shards[0].tasks.push_back([delayed]() {
      if (!uv_is_closing(reinterpret_cast<uv_handle_t*>(&delayed->handle))) {
        uv_timer_stop(&delayed->handle);
        uv_close(reinterpret_cast<uv_handle_t*>(&delayed->handle),
                 DeleteDelayedTask);
      }
    });
    posted = true;
  }
  if (posted) {
    impl.Wake();
  }
}

uv_loop_t* NetworkThread::loop() const {
  return &impl_->loop;
}

}  // namespace net
