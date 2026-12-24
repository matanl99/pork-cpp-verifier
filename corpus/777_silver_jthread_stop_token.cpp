// pork-args: --silver
// std-trust: builtin
//
// SLV-159, SLV-158: a function that takes the std::jthread's std::stop_token
// first runs at the start with a token that carries nothing: whether a stop
// was requested is unknown at every query, before and after request_stop().
// A loop that only a stop ends meets the loop bound. Only request_stop()
// on the std::jthread, or its destructor, requests a stop: a thread joined
// with no request before join() saw none. A stop once requested stays
// requested, and the first request_stop() makes it.

#include <cassert>
#include <functional>
#include <stop_token>
#include <thread>
#include <vector>

// rules: SLV-158, SLV-159
// expect: silver: assuming std::stop_token::stop_requested
void report(std::stop_token token, int& state) { state = token.stop_requested() ? 1 : 2; }

// rules: SLV-158, SLV-159
// expect: silver: assuming std::stop_token::stop_requested
void steps(std::stop_token token, int& last) {
  for (int step = 0; step < 5 && !token.stop_requested(); ++step) last = step;
}

// rules: SLV-158, SLV-159
// expect: stone: not silver: loop proof reached the unrolling limit of
void until_stopped(std::stop_token token, int& state) {
  while (!token.stop_requested()) state = 3;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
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
// expect: stone: not silver: loop proof reached the unrolling limit of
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

// rules: SLV-159
// expect: stone: not silver: assertion 'state == 1'
int reported_as_stopped() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  worker.join();
  assert(state == 1);
  return state;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'state == 2'
int asked_then_joined() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  worker.request_stop();
  worker.join();
  assert(state == 2);
  return state;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'state == 2'
int ended_by_destructor() {
  int state = 0;
  {
    std::jthread worker(report, std::ref(state));
  }
  assert(state == 2);
  return state;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'state == 2'
int joined_when_asked(bool asked) {
  int state = 0;
  {
    std::jthread worker(report, std::ref(state));
    if (asked) worker.join();
  }
  assert(state == 2);
  return state;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int joined_when_asked_right(bool asked) {
  int state = 0;
  {
    std::jthread worker(report, std::ref(state));
    if (asked) worker.join();
  }
  assert(asked ? state == 2 : state >= 1);
  return state;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int lambda_not_stopped() {
  bool seen = true;
  std::jthread worker([&seen](std::stop_token token) { seen = token.stop_requested(); });
  worker.join();
  assert(!seen);
  return seen ? 1 : 0;
}

// A thread that starts its own: the inner one is stopped by its
// destructor, which the outer join() does not rule out.
// rules: SLV-158, SLV-159
// expect: silver: assuming std::stop_token::stop_requested
void starts_inner(std::stop_token token, int& inner, int& outer) {
  {
    std::jthread helper(report, std::ref(inner));
  }
  outer = token.stop_requested() ? 1 : 2;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'inner == 2'
int inner_stopped() {
  int inner = 0;
  int outer = 0;
  std::jthread worker(starts_inner, std::ref(inner), std::ref(outer));
  worker.join();
  assert(inner == 2);
  return inner + outer;
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int outer_not_stopped() {
  int inner = 0;
  int outer = 0;
  std::jthread worker(starts_inner, std::ref(inner), std::ref(outer));
  worker.join();
  assert(outer == 2 && inner >= 1);
  return inner + outer;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'state == 2'
int vector_thread_stopped() {
  int state = 0;
  {
    std::vector<std::jthread> workers;
    workers.emplace_back(report, std::ref(state));
  }
  assert(state == 2);
  return state;
}

// A stop once requested stays requested ([stoptoken.mem]): on one token a
// query after a true one is true. Two tokens are two stop states.
// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_requested
bool stays_stopped(std::stop_token token) {
  bool first = token.stop_requested();
  bool second = token.stop_requested();
  assert(!first || second);
  return second;
}

// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_requested
bool stays_stopped_by_reference(const std::stop_token& token) {
  bool first = token.stop_requested();
  bool second = token.stop_requested();
  bool third = token.stop_requested();
  assert(!first || (second && third));
  return third;
}

// rules: SLV-158
// expect: stone: not silver: assertion 'first || !second'
bool stopped_later(std::stop_token token) {
  bool first = token.stop_requested();
  bool second = token.stop_requested();
  assert(first || !second);
  return second;
}

// rules: SLV-158
// expect: stone: not silver: assertion 'one == other'
bool two_tokens(std::stop_token mine, std::stop_token theirs) {
  bool one = mine.stop_requested();
  bool other = theirs.stop_requested();
  assert(one == other);
  return one;
}

// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_requested
void observe_twice(std::stop_token token, int& seen) {
  bool first = token.stop_requested();
  seen = first && !token.stop_requested() ? 3 : (first ? 1 : 2);
}

// rules: SLV-159
// expect: silver: assuming std::jthread
int observed_never_undone() {
  int seen = 0;
  std::jthread worker(observe_twice, std::ref(seen));
  worker.request_stop();
  worker.join();
  assert(seen == 1 || seen == 2);
  return seen;
}

// The request is not known to come before the worker's first query.
// rules: SLV-159
// expect: stone: not silver: assertion 'state == 1'
int asked_not_first() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  worker.request_stop();
  worker.join();
  assert(state == 1);
  return state;
}

// [stopsource.mem]: request_stop() is true when this call made the request.
// rules: SLV-159
// expect: silver: assuming std::jthread
int asked_twice() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  bool first = worker.request_stop();
  bool second = worker.request_stop();
  worker.join();
  assert(first && !second);
  return state;
}

// rules: SLV-159
// expect: stone: not silver: assertion 'second'
int asked_twice_wrong() {
  int state = 0;
  std::jthread worker(report, std::ref(state));
  worker.request_stop();
  bool second = worker.request_stop();
  worker.join();
  assert(second);
  return state;
}
