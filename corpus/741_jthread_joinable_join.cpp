// STN-206: t.joinable() is false only after t.join(), since t is never moved
// or detached. On the edge where it is false the thread has ended, and so
// have its loans: after `if (t.joinable()) t.join();` the function may use
// what the thread borrowed. Where joinable() is true, or where the join may
// be skipped for another reason, the loans stay.
// std-trust: builtin
#include <functional>
#include <thread>

// rules: STN-206
// expect: stone
void transmit(int& out) {
  out = 42;
}

// rules: STN-206
// expect: stone: assuming std::jthread::join, std::jthread::joinable, throws std::system_error
int guarded() {
  // expect-warning: the initialisation of 'out' has no effect
  int out = 0;
  std::jthread t(transmit, std::ref(out));
  if (t.joinable()) t.join();
  return out;
}

// rules: STN-206
// expect: stone: assuming std::jthread::join, std::jthread::joinable, std::jthread::request_stop, throws std::system_error
int stop_then_guarded() {
  // expect-warning: the initialisation of 'out' has no effect
  int out = 0;
  std::jthread t(transmit, std::ref(out));
  t.request_stop();
  if (t.joinable()) t.join();
  return out;
}

// rules: STN-206
// expect: stone: assuming std::jthread::join, std::jthread::joinable, throws std::system_error
int join_while_joinable() {
  // expect-warning: the initialisation of 'out' has no effect
  int out = 0;
  std::jthread t(transmit, std::ref(out));
  while (t.joinable()) t.join();
  return out;
}

// The joinable() test alone joins nothing.
// rules: STN-206
// expect: not-stone: uses 'out' while the task of 't' may write 'out' (STN-206)
int test_only() {
  int out = 0;
  std::jthread t(transmit, std::ref(out));
  if (t.joinable()) {
  }
  return out;
}

// rules: STN-206
// expect: not-stone: uses 'out' while the task of 't' may write 'out' (STN-206)
int other_condition(bool b) {
  int out = 0;
  std::jthread t(transmit, std::ref(out));
  if (b && t.joinable()) t.join();
  return out;
}

// rules: STN-206
// expect: not-stone: uses 'out' while the task of 't' may write 'out' (STN-206)
int read_before_join() {
  int out = 0;
  std::jthread t(transmit, std::ref(out));
  if (t.joinable()) {
    int r = out;
    t.join();
    return r;
  }
  return out;
}

// Only t's loans end.
// rules: STN-206
// expect: not-stone: uses 'b' while the task of 'u' may write 'b' (STN-206)
int other_thread_still_runs() {
  int a = 0;
  int b = 0;
  std::jthread t(transmit, std::ref(a));
  std::jthread u(transmit, std::ref(b));
  if (t.joinable()) t.join();
  return a + b;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"guarded", [] { return guarded() == 42 ? 0 : 1; }},
               {"stop_then_guarded", [] { return stop_then_guarded() == 42 ? 0 : 1; }},
               {"join_while_joinable", [] { return join_while_joinable() == 42 ? 0 : 1; }},
               {"test_only", [] { return test_only() >= 0 ? 0 : 1; }},
               {"other_condition", [] { return other_condition(false) >= 0 ? 0 : 1; }},
               {"read_before_join", [] { return read_before_join() >= 0 ? 0 : 1; }},
               {"other_thread_still_runs", [] { return other_thread_still_runs() >= 0 ? 0 : 1; }})
#endif
