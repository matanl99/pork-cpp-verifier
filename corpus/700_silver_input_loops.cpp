// pork-args: --silver
// std-trust: builtin
// SLV-154: a loop that reads until the input ends, with a round of
// SLV-125, is proved by induction over the step's contract: its
// precondition, which reads no value read, is the invariant.
#include <pork/annotations.hpp>

#include <iostream>
#include <string>

// rules: SLV-154
// expect: silver
long add_bounded(long sum, long x) {
  PORK_PRE(sum >= -1000000 && sum <= 1000000);
  PORK_POST(long r, r >= -1000000 && r <= 1000000);
  if (x > 1000 || x < -1000) return sum;
  if (sum + x > 1000000 || sum + x < -1000000) return sum;
  return sum + x;
}

// rules: SLV-154
// expect: silver: assuming input std::cin
long sum_console() {
  long sum = 0;
  long x = 0;
  while (std::cin >> x) sum = add_bounded(sum, x);
  return sum;
}

// The state after the loop has any value the invariant allows.
// rules: SLV-154
// expect: silver: assuming input std::istream&
long sum_plus_one(std::istream& in) {
  long sum = 0;
  long x = 0;
  while (in >> x) sum = add_bounded(sum, x);
  return sum + 1;
}

struct Tally {
  int count = 0;
  long total = 0;
};

// rules: SLV-154
// expect: silver
bool take(Tally& t, int v) {
  PORK_PRE(t.count >= 0 && t.count <= 1000 && t.total >= 0 && t.total <= 1000000);
  PORK_POST(bool ok, t.count >= 0 && t.count <= 1000 && t.total >= 0 && t.total <= 1000000);
  if (t.count == 1000 || v < 0 || v > 1000 || t.total > 1000000 - v) return false;
  t.count += 1;
  t.total += v;
  return true;
}

// A T& argument as the state, and a round that may stop the loop.
// rules: SLV-154
// expect: silver: assuming input std::istream&
long tally(std::istream& in) {
  Tally t;
  int v = 0;
  while (in >> v) {
    if (!take(t, v)) break;
  }
  return t.total + t.count;
}

// rules: SLV-154
// expect: silver: assuming std::basic_string::size
std::size_t longer(std::size_t longest, const std::string& line) {
  PORK_PRE(longest <= 1000);
  PORK_POST(std::size_t r, r <= 1000);
  return line.size() > longest && line.size() <= 1000 ? line.size() : longest;
}

// rules: SLV-154
// expect: silver: assuming input std::istream&
std::size_t longest_line(std::istream& in) {
  std::size_t longest = 0;
  std::string line;
  while (std::getline(in, line)) longest = longer(longest, line);
  return longest + 1;
}

// --- not proved ------------------------------------------------------------

// rules: SLV-154
// expect: silver
long weak_post(long sum, long x) {
  PORK_PRE(sum >= 0 && sum <= 100);
  PORK_POST(long r, r >= 0);
  if (x < 0 || x > 10) return sum;
  return sum <= 90 ? sum + x : sum;
}

// The postcondition does not keep the precondition: the round after a
// jump starts from any sum >= 0.
// rules: SLV-154
// expect: stone: not silver: precondition of 'weak_post'
long sum_weak() {
  long sum = 0;
  long x = 0;
  while (std::cin >> x) sum = weak_post(sum, x);
  return sum;
}

// rules: SLV-154
// expect: silver
long add_bit(long sum, long x) {
  PORK_PRE(sum >= 0 && sum <= 100 && x >= 0 && x <= 1);
  PORK_POST(long r, r >= 0 && r <= 100);
  return sum + x <= 100 ? sum + x : sum;
}

// The precondition reads the value read, which may be anything: no
// induction, and the first round may fail it.
// rules: SLV-154
// expect: stone: not silver: precondition of 'add_bit'
long sum_bits() {
  long sum = 0;
  long x = 0;
  while (std::cin >> x) sum = add_bit(sum, x);
  return sum;
}
