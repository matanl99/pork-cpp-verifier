// pork-args: --silver --no-warnings
// std-trust: builtin
// SLV-211: std::find and std::count compare class elements with the
// program's operator==. SLV-212: NAN and quiet_NaN() are NaN values.
#include <algorithm>
#include <cassert>
#include <cmath>
#include <limits>
#include <vector>

struct Entry {
  int key;
  int payload;
  // rules: STN-1
  // expect: silver
  friend bool operator==(const Entry& a, const Entry& b) { return a.key == b.key; }
};

struct Pair {
  int a;
  int b;
  // rules: STN-1
  // expect: silver
  bool operator==(const Pair&) const = default;
};

// rules: SLV-211, SLV-139
// expect: silver: assuming
bool first_equal_key() {
  std::vector<Entry> c{{1, 7}, {2, 8}, {2, 9}};
  auto it = std::find(c.begin(), c.end(), Entry{2, 0});
  assert(it != c.end() && it->payload == 8);
  return true;
}

// rules: SLV-211, SLV-139
// expect: later_key: stone: not silver (error): assertion 'it->payload == 9'
bool later_key() {
  std::vector<Entry> c{{1, 7}, {2, 8}, {2, 9}};
  auto it = std::find(c.begin(), c.end(), Entry{2, 0});
  assert(it->payload == 9);
  return true;
}

// rules: SLV-211, SLV-139
// expect: silver: assuming
bool count_by_key() {
  std::vector<Entry> c{{1, 7}, {2, 8}, {2, 9}};
  long n = std::count(c.begin(), c.end(), Entry{2, 5});
  assert(n == 2);
  return true;
}

// rules: SLV-211, SLV-139
// expect: silver: assuming
bool count_defaulted() {
  std::vector<Pair> c{{1, 7}, {2, 8}, {2, 9}};
  long n = std::count(c.begin(), c.end(), Pair{2, 9});
  assert(n == 1);
  return true;
}

// -0.0 equals 0.0; a NaN equals nothing.
// rules: SLV-212
// expect: silver: assuming
bool zeros_and_nan() {
  std::vector<double> c{1.0, -0.0, 0.0, NAN};
  auto it = std::find(c.begin(), c.end(), 0.0);
  long d = it - c.begin();
  long n = std::count(c.begin(), c.end(), 0.0);
  assert(d == 1 && n == 2);
  return true;
}

// rules: SLV-212
// expect: silver: assuming
bool nan_is_not_less() {
  std::vector<double> c{1.0, -0.0, 0.0, NAN};
  auto it = std::find_if_not(c.begin(), c.end(), [](double x) { return x < 3.0; });
  long d = it - c.begin();
  assert(d == 3);
  return true;
}

// rules: SLV-212
// expect: nan_equal: stone: not silver (error): assertion 'q == q'
bool nan_equal() {
  float q = NAN;
  assert(q == q);
  return true;
}

// rules: SLV-212
// expect: nan_sorted: stone: not silver (error): precondition of 'std::sort': operator< is a strict weak ordering (no NaN)
bool nan_sorted() {
  std::vector<double> samples{1.0, std::numeric_limits<double>::quiet_NaN()};
  std::sort(samples.begin(), samples.end());
  return true;
}

// The sign of a NaN is not fixed, and a conversion keeps whatever it is:
// neither claim is proved.
// rules: SLV-212
// expect: sign_after_widening: stone: not silver (error): assertion '!std::signbit(x)'
bool sign_after_widening() {
  float y = -NAN;
  double x = y;
  assert(!std::signbit(x));
  return true;
}

// rules: SLV-212
// expect: sign_after_narrowing: stone: not silver (error): assertion 'std::signbit(x)'
bool sign_after_narrowing() {
  double y = -std::numeric_limits<double>::quiet_NaN();
  float x = static_cast<float>(y);
  assert(std::signbit(x));
  return true;
}
