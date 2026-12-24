// STN-249: a local std::thread joined by the statement right after its
// declaration, and used nowhere else. Nothing runs between the start and the
// join, so nothing can leave it joinable for its destructor, which would call
// std::terminate. Every other form is rejected.
// std-trust: builtin
#include <pork/annotations.hpp>
#include <functional>
#include <stdexcept>
#include <thread>

// rules: STN-249
// expect: stone
void send(int& x) {
  x = 42;
}

// rules: STN-249
// expect: stone
void store(int& out, int v) {
  out = v + 1;
}

// rules: STN-249
// expect: stone: assuming std::thread::join, type std::thread
int joined() {
  int x = 0;
  std::thread t(send, std::ref(x));
  t.join();
  return x;
}

// rules: STN-249
// expect: stone: assuming std::thread::join, type std::thread
int joined_value(int v) {
  PORK_PRE(v < 1000);
  int out = 0;
  std::thread t(store, std::ref(out), v);
  t.join();
  return out;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is not joined by `t.join();` right after its declaration
int never_joined() {
  int x = 0;
  std::thread t(send, std::ref(x));
  return x;
}

// The function reads x while the thread may write it.
// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is not joined by `t.join();` right after its declaration
int read_before_join() {
  int x = 0;
  std::thread t(send, std::ref(x));
  int y = x;
  t.join();
  return y + x;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is not joined by `t.join();` right after its declaration
int early_return(bool stop) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (stop) return 0;
  t.join();
  return x;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is not joined by `t.join();` right after its declaration
int throws_before_join(int v) {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (v < 0) throw std::invalid_argument("v");
  t.join();
  return x;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is not joined by `t.join();` right after its declaration
int detached() {
  int x = 0;
  std::thread t(send, std::ref(x));
  t.detach();
  return 0;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is not joined by `t.join();` right after its declaration
int joinable_check() {
  int x = 0;
  std::thread t(send, std::ref(x));
  if (t.joinable()) t.join();
  return x;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is used other than by the join() right after its declaration
int joined_twice() {
  int x = 0;
  std::thread t(send, std::ref(x));
  t.join();
  t.join();
  return x;
}

// rules: STN-249
// expect: not-stone: local variable 't' of type std::thread is used other than by the join() right after its declaration
int moved_after_join() {
  int x = 0;
  std::thread t(send, std::ref(x));
  t.join();
  std::thread u = std::move(t);
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"joined", [] { return joined() == 42 ? 0 : 1; }},
               {"joined_value", [] { return joined_value(4) == 5 ? 0 : 1; }})
#endif
