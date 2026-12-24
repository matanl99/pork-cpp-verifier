// pork-args: --silver
//
// SLV-158: a std::stop_token carries nothing the proof follows. Whether a
// stop was requested, or could be, is an unknown value at every query, as
// another thread may request it at any time. A loop that only a stop ends
// meets the loop bound as any loop does.

#include <stop_token>

// rules: SLV-158
// expect: silver
void step(int& x) {
  x = x >= 1000 || x < 0 ? 0 : x + 1;
}

// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_requested
void count_until_stopped(std::stop_token stop, int& x) {
  for (int i = 0; i < 50 && !stop.stop_requested(); ++i) step(x);
}

// Both answers are possible: the result is not known.
// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_requested
int asked_twice(std::stop_token stop) {
  int n = 0;
  if (stop.stop_requested()) ++n;
  if (stop.stop_requested()) ++n;
  return n;
}

// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_possible
bool can_stop(const std::stop_token& stop) {
  return stop.stop_possible();
}

// rules: SLV-158
// expect: silver: assuming std::stop_token::stop_requested
void pass_on(std::stop_token stop, int& x) {
  count_until_stopped(stop, x);
}

// The first answer does not decide the second: 100 / (n - 1) may divide by
// zero.
// rules: SLV-158
// expect: stone: not silver (error): division by zero
int divides_by_answers(std::stop_token stop) {
  int n = 0;
  if (stop.stop_requested()) ++n;
  if (!stop.stop_requested()) ++n;
  return 100 / (n - 1);
}

// Only a stop ends it.
// rules: SLV-158
// expect: stone: not silver (model limit): loop proof reached the unrolling limit of
void until_stopped(std::stop_token stop, int& x) {
  while (!stop.stop_requested()) step(x);
}
