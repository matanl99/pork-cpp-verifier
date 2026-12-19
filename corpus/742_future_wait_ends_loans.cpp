// STN-192, STN-208: wait() on a local future from std::async returns when the
// task has ended, as if joined, and a deferred task runs in it. The loans of
// that future end there, as with get(). wait_for and wait_until may return
// first; a wait on one path only, or on another future, ends nothing.
// std-trust: builtin
#include <functional>
#include <future>

// rules: STN-208
// expect: stone
void update(int& price) {
  price = 120;
}

// rules: STN-192
// expect: stone
int quote(const int& base) {
  return base / 2;
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::wait, std::ref
int waited() {
  int price = 0;
  auto f = std::async(std::launch::async, update, std::ref(price));
  f.wait();
  return price;
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::wait, std::ref
int deferred_waited() {
  int price = 0;
  auto f = std::async(std::launch::deferred, update, std::ref(price));
  f.wait();
  return price;
}

// rules: STN-208
// expect: stone: assuming std::async, std::future::get, std::future::wait, std::ref
int write_between_wait_and_get() {
  int price = 0;
  auto f = std::async(std::launch::async, update, std::ref(price));
  f.wait();
  price = price + 1;
  f.get();
  return price;
}

// rules: STN-192
// expect: stone: assuming std::async, std::cref, std::future::get, std::future::wait
int readers_waited() {
  int base = 100;
  auto a = std::async(std::launch::async, quote, std::cref(base));
  auto b = std::async(std::launch::async, quote, std::cref(base));
  a.wait();
  b.wait();
  base = 1;
  int x = a.get();
  int y = b.get();
  return x + y + base;
}

// rules: STN-208
// expect: not-stone: uses 'price' while the task of 'f' may write 'price' (STN-208)
int waited_on_one_path(bool b) {
  int price = 0;
  auto f = std::async(std::launch::async, update, std::ref(price));
  if (b) f.wait();
  return price;
}

// Only a's loans end; b still reads base.
// rules: STN-192
// expect: not-stone: changes 'base' while the task of 'b' may read 'base' (STN-192)
int one_left() {
  int base = 100;
  auto a = std::async(std::launch::async, quote, std::cref(base));
  auto b = std::async(std::launch::async, quote, std::cref(base));
  a.wait();
  base = 1;
  return b.get();
}

// rules: STN-208
// expect: not-stone: uses 'b' while the task of 'g' may write 'b' (STN-208)
int other_future_runs() {
  int a = 0;
  int b = 0;
  auto f = std::async(std::launch::async, update, std::ref(a));
  auto g = std::async(std::launch::async, update, std::ref(b));
  f.wait();
  return a + b;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"waited", [] { return waited() == 120 ? 0 : 1; }},
               {"deferred_waited", [] { return deferred_waited() == 120 ? 0 : 1; }},
               {"write_between_wait_and_get", [] { return write_between_wait_and_get() == 121 ? 0 : 1; }},
               {"readers_waited", [] { return readers_waited() == 101 ? 0 : 1; }},
               {"waited_on_one_path", [] { return waited_on_one_path(false) >= 0 ? 0 : 1; }},
               {"one_left", [] { return one_left() >= 0 ? 0 : 1; }},
               {"other_future_runs", [] { return other_future_runs() >= 0 ? 0 : 1; }})
#endif
