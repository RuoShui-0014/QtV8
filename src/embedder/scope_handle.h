#pragma once

#include <v8.h>

namespace embedder {

template <typename T>
  requires(std::is_base_of_v<v8::Data, T>)
class ScopeHandle {
 public:
  ScopeHandle() = default;
  ScopeHandle(v8::Isolate* isolate, v8::Local<T> value)
      : isolate_{isolate}, handle_{isolate, value} {}
  ScopeHandle(ScopeHandle& other) noexcept
      : isolate_{other.isolate_}, handle_{other.handle_.Pass()} {}
  ScopeHandle(ScopeHandle&& other) noexcept {
    isolate_ = std::exchange(other.isolate_, nullptr);
    handle_ = std::move(other.handle_);
  }
  ~ScopeHandle() { Clear(); }

  ScopeHandle& operator=(ScopeHandle&& other) noexcept {
    isolate_ = std::exchange(other.isolate_, nullptr);
    handle_ = std::move(other.handle_);
    return *this;
  }

  v8::Local<T> Get() const { return handle_.Get(isolate_); }
  v8::Local<T> Get(v8::Isolate* isolate) const { return handle_.Get(isolate); }
  void Clear() { handle_.Reset(); }
  void Reset(v8::Isolate* isolate, v8::Local<T> value) {
    handle_.Reset(isolate, value);
  }
  void SetWeak() { handle_.SetWeak(); }
  template <typename P>
  void SetWeak(P* parameters,
               void (*callback)(const v8::WeakCallbackInfo<P>&),
               v8::WeakCallbackType type = v8::WeakCallbackType::kParameter) {
    handle_.SetWeak(parameters, callback, type);
  }
  void ClearWeak() { handle_.template ClearWeak<void>(); }

  bool IsEmpty() const { return handle_.IsEmpty(); }
  bool IsWeak() const { return handle_.IsWeak(); }

 private:
  v8::Isolate* isolate_{nullptr};
  v8::Global<T> handle_;
};

template <>
class ScopeHandle<v8::Context> {
 public:
  ScopeHandle() = default;
  ScopeHandle(v8::Isolate* isolate, const v8::Local<v8::Context> context)
      : isolate_{isolate}, handle_{isolate, context} {}
  ScopeHandle(ScopeHandle& other) noexcept
      : isolate_{other.isolate_}, handle_{other.handle_.Pass()} {}
  ScopeHandle(ScopeHandle&& other) noexcept {
    isolate_ = std::exchange(other.isolate_, nullptr);
    handle_ = std::move(other.handle_);
  }
  ~ScopeHandle() { Clear(); }

  ScopeHandle& operator=(ScopeHandle&& other) noexcept {
    isolate_ = std::exchange(other.isolate_, nullptr);
    handle_ = std::move(other.handle_);
    return *this;
  }

  v8::Isolate* GetIsolate() const { return isolate_; }

  v8::Local<v8::Context> Get() const { return handle_.Get(isolate_); }
  v8::Local<v8::Context> Get(v8::Isolate* isolate) const {
    return handle_.Get(isolate);
  }
  void Clear() {
    handle_.Reset();
    isolate_ = nullptr;
  }
  void Reset(v8::Isolate* isolate, const v8::Local<v8::Context> value) {
    handle_.Reset(isolate, value);
  }
  void SetWeak() { handle_.SetWeak(); }
  template <typename P>
  void SetWeak(P* parameters,
               void (*callback)(const v8::WeakCallbackInfo<P>&),
               v8::WeakCallbackType type = v8::WeakCallbackType::kParameter) {
    handle_.SetWeak(parameters, callback, type);
  }
  void ClearWeak() { handle_.ClearWeak(); }

  bool IsEmpty() const { return handle_.IsEmpty(); }
  bool IsWeak() const { return handle_.IsWeak(); }

 private:
  v8::Isolate* isolate_{nullptr};
  v8::Global<v8::Context> handle_;
};

}  // namespace embedder
