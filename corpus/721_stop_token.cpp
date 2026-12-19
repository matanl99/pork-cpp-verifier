// STN-211: a std::jthread hands its function a std::stop_token when the
// function's first parameter is one. A std::stop_token parameter, by value
// or const&, may be asked stop_requested() and stop_possible(), and given on
// to another std::stop_token parameter; the library synchronizes its stop
// state. Nothing else of it, and no std::stop_callback or std::stop_source.
// std-trust: builtin
#include <functional>
#include <stop_token>
#include <thread>
#include <vector>

// rules: STN-211
// expect: stone
void step(int& x) {
  x = x >= 1000 || x < 0 ? 0 : x + 1;
}

// rules: STN-211
// expect: stone: assuming std::stop_token::stop_requested
void count_until_stopped(std::stop_token stop, int& x) {
  for (int i = 0; i < 100000 && !stop.stop_requested(); ++i) step(x);
}

// rules: STN-211
// expect: stone: assuming std::stop_token::stop_possible
bool can_stop(const std::stop_token& stop) {
  return stop.stop_possible();
}

// rules: STN-211
// expect: stone: assuming std::stop_token::stop_requested
void pass_on(std::stop_token stop, int& x) {
  count_until_stopped(stop, x);
}

// rules: STN-211, STN-206, STN-208
// expect: stone: assuming
int stopped_by_destructor() {
  int a = 0;
  {
    std::jthread worker(count_until_stopped, std::ref(a));
  }
  return a;
}

// rules: STN-211, STN-206
// expect: stone: assuming
int stopped_by_request() {
  int a = 0;
  {
    std::jthread worker(count_until_stopped, std::ref(a));
    worker.request_stop();
    worker.join();
  }
  return a;
}

// rules: STN-211, STN-209
// expect: stone: assuming
int lambda_with_token() {
  int a = 0;
  {
    std::jthread worker([&a](std::stop_token stop) {
      while (!stop.stop_requested()) step(a);
    });
  }
  return a;
}

// rules: STN-211, STN-210
// expect: stone: assuming
int vector_of_stoppable(int n) {
  std::vector<int> counts(4, 0);
  int a = 0;
  {
    std::vector<std::jthread> workers;
    for (int i = 0; i < n; ++i) {
      workers.emplace_back(count_until_stopped, std::ref(a));
      workers.clear();
    }
  }
  return a + counts[0];
}

// --- rejected ---

// rules: STN-211
// expect: not-stone: parameter 'stop' has type std::stop_token &: only a std::stop_token by value or const& (STN-211)
void token_by_reference(std::stop_token& stop) {
  (void)stop.stop_requested();
}

// rules: STN-211
// expect: not-stone: return type std::stop_token
std::stop_token returned(std::stop_token stop) {
  return stop;
}

// rules: STN-211
// expect: not-stone: local variable 'copy' has type std::stop_token
bool kept(std::stop_token stop) {
  std::stop_token copy = stop;
  return copy.stop_requested();
}

// A callback runs in the thread that requests the stop.
// rules: STN-211
// expect: not-stone: local variable 'callback' has type std::stop_callback
void with_callback(std::stop_token stop) {
  std::stop_callback callback(stop, [] {});
}

// rules: STN-211
// expect: not-stone: local variable 'source' has type std::stop_source
bool own_source() {
  std::stop_source source;
  return source.stop_requested();
}

// rules: STN-211, STN-206
// expect: not-stone: uses 'a' while the task of 'worker' may write 'a' (STN-206)
int read_while_running() {
  int a = 0;
  std::jthread worker(count_until_stopped, std::ref(a));
  return a;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"stopped_by_destructor", [] { return stopped_by_destructor() >= 0 ? 0 : 1; }},
               {"stopped_by_request", [] { return stopped_by_request() >= 0 ? 0 : 1; }},
               {"lambda_with_token", [] { return lambda_with_token() >= 0 ? 0 : 1; }},
               {"vector_of_stoppable", [] { return vector_of_stoppable(3) >= 0 ? 0 : 1; }},
               {"read_while_running", [] { return read_while_running() >= 0 ? 0 : 1; }})
#endif
