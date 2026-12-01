import dao.base;

#include <cstdio>

namespace {

class Counter : public dao::base::ThreadSafeRefCounter<Counter> {
 public:
  explicit Counter(int initial) : value(initial) {}
  int value;
};

}  // namespace

int main() {
  dao::base::RefCounter<Counter> counter{new Counter(41)};

  dao::base::Result<int, void> result{counter->value + 1};

  dao::base::FlatHashMap<int, int> map;
  map[1] = 2;

  dao::base::Callback<int(int)> callback = [](int value) { return value * 2; };

  dao::base::LazyWaiter<int> waiter;
  waiter.SetValue(7);
  auto waited = waiter.WaitFor();

  int guarded = 0;
  {
    dao::base::ScopeGuard guard{[&guarded] { ++guarded; },
                                [&guarded] { guarded += 10; }};
  }

  const bool ok = result.HasValue() && result.Value() == 42 && map[1] == 2 &&
                  callback(3) == 6 && waited.HasValue() &&
                  waited.Value() == 7 && guarded == 11 &&
                  counter.Get() != nullptr;
  std::printf("dao.base module test: %s\n", ok ? "PASS" : "FAIL");
  return ok ? 0 : 1;
}
