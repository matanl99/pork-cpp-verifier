// pork-args: --silver
// std-trust: builtin
//
// SLV-159, SLV-158: a function that takes the std::jthread's std::stop_token
// first runs at the start with a token that carries nothing: whether a stop
// was requested is unknown at every query, before and after request_stop().
// A loop that only a stop ends meets the loop bound.

#include <cassert>
#include <functional>
#include <stop_token>
#include <thread>

// rules: SLV-158, SLV-159
// expect: silver: assuming std::stop_token::stop_requested
void report(std::stop_token token, int& state) { state = token.stop_requested() ? 1 : 2; }

// rules: SLV-158, SLV-159
// expect: silver: assuming std::stop_token::stop_requested
void steps(std::stop_token token, int& last) {
  for (int step = 0; step < 5 && !token.stop_requested(); ++step) last = step;
}

// rules: SLV-158, SLV-159
// expect: stone: not silver: loop may need more than
void until_stopped(std::stop_token token, int& state) {
  while (!token.stop_requested()) state = 3;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'state == 2'
int reported_as_running() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  worker.join();
  assert(state == 2);
  return state;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int reported_either() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  worker.join();
  assert(state == 1 || state == 2);
  return state;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'last == 4'
int all_steps() {
  int last = -1;
  std::jthread worker(steps, std::ref(last));
  worker.request_stop();
  worker.join();
  assert(last == 4);
  return last;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int some_steps() {
  int last = -1;
  std::jthread worker(steps, std::ref(last));
  bool asked = worker.request_stop();
  worker.join();
  assert(last <= 4);
  return last + (asked ? 1 : 0);
}

// rules: SLV-159
// expect: stone: not silver: loop may need more than
int stopped() {
  int state = 0;
  std::jthread worker(until_stopped, std::ref(state));
  worker.request_stop();
  worker.join();
  return state;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int lambda_with_token() {
  int state = 0;
  std::jthread worker([&state](std::stop_token token) { state = token.stop_requested() ? 5 : 6; });
  worker.join();
  assert(state >= 5);
  return state;
}
