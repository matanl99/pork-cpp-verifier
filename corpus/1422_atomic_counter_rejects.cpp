// STN-265: what stays rejected around an atomic counter: other operations,
// an order written out, other atomics, an atomic inside another type, and
// the plain data that a counter does not protect.
// std-trust: builtin
#include <array>
#include <atomic>
#include <memory>
#include <thread>

// rules: STN-265
// reasons: STN-265 threads
// expect: not-stone: calls std::atomic::fetch_add with a memory order other than the default (STN-265)
int relaxed(std::atomic<int>& hits) { return hits.fetch_add(1, std::memory_order_relaxed); }

// Even the default order, written out.
// rules: STN-265
// expect: not-stone: calls std::atomic::load with a memory order other than the default (STN-265)
int written_out(std::atomic<int>& hits) { return hits.load(std::memory_order_seq_cst); }

// rules: STN-265
// expect: not-stone: calls std::atomic::exchange: only load, store, fetch_add and fetch_sub, with the default order (STN-265)
int swap_in(std::atomic<int>& hits) { return hits.exchange(3); }

// rules: STN-265
// expect: not-stone: calls std::atomic::compare_exchange_strong: only load, store, fetch_add and fetch_sub
bool compare(std::atomic<int>& hits, int& seen) { return hits.compare_exchange_strong(seen, 1); }

// rules: STN-265
// expect: not-stone: calls std::atomic::operator++: only load, store, fetch_add and fetch_sub
int increment(std::atomic<int>& hits) { return ++hits; }

// rules: STN-265
// expect: not-stone: calls std::atomic::operator int: only load, store, fetch_add and fetch_sub
int converted(std::atomic<int>& hits) { return hits; }

enum class Phase { start, stop };
// rules: STN-265, STN-169
// expect: not-stone: threads are not supported (STN-169)
Phase phase(std::atomic<Phase>& p) { return p.load(); }

// rules: STN-265, STN-169
// expect: not-stone: threads are not supported (STN-169)
int ref_view(int& x) { return std::atomic_ref<int>(x).load(); }

struct Stats {
  std::atomic<int> hits{0};
};
// rules: STN-265
// expect: not-stone: std::atomic<int> inside another type is not (STN-265)
int in_struct(Stats& s) { return s.hits.load(); }

// rules: STN-265
// expect: not-stone: threads are not supported (STN-169)
int in_array() {
  std::array<std::atomic<int>, 2> a{};
  return a[0].load();
}

// rules: STN-265
// expect: not-stone: threads are not supported (STN-169)
int in_unique() {
  auto p = std::make_unique<std::atomic<int>>(0);
  return p->load();
}

// A flag does not order the plain data around it: only the counter itself
// is exempt from the race check.
// rules: STN-265, STN-206
// expect: not-stone: loans: uses 'data' while the task of 't' may write 'data' (STN-206)
int publish() {
  int data = 0;
  std::atomic<bool> ready{false};
  std::jthread t([&data, &ready] {
    data = 42;
    ready.store(true);
  });
  while (!ready.load()) {
  }
  int seen = data;
  t.join();
  return seen;
}

// A plain int stays a race.
// rules: STN-206
// expect: not-stone: loans: uses 'n' while the task of 't' may write 'n' (STN-206)
int plain_count() {
  int n = 0;
  std::jthread t([&n] { ++n; });
  int seen = n;
  t.join();
  return seen;
}
