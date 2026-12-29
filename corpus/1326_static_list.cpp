// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <initializer_list>
#include <cassert>
#include <pork/annotations.hpp>

using Scores = std::initializer_list<int>;

// rules: STN-71, STN-99, BRZ-2, SLV-187
// expect: silver: assuming
int sum(int base) {
  PORK_DEPENDS_RESULT(base);
  static constexpr auto points = {6, -2, 8};
  int total = 0;
  for (int point : points) total += point;
  assert(total == 12);
  return base ^ total;
}

// rules: STN-71, STN-99, SLV-187
// expect: silver: assuming
bool count() {
  static constexpr Scores values{9, 6};
  assert(values.size() == 2);
  return values.size() > 0;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on seed
// expect-violation
int hidden_input(int seed) {
  PORK_DEPENDS_RESULT();
  static constexpr Scores mask{5, 6};
  int result = seed;
  for (int x : mask) result ^= x;
  return result;
}

// rules: STN-71, STN-99, BRZ-2, SLV-187
// expect: silver: assuming
int flags() {
  PORK_DEPENDS_RESULT();
  static constexpr std::initializer_list<bool> items{false, true, true};
  int result = 0;
  for (bool b : items)
    if (b) ++result;
  assert(result == 2);
  return result;
}

// rules: STN-143, SLV-61
// expect: silver
constexpr int weight() {
  if consteval {
    return 7;
  } else {
    return 3;
  }
}

// rules: STN-71, STN-99, STN-143, SLV-187
// expect: silver: assuming
int at_compile_time() {
  static constexpr Scores weights{weight(), 1};
  int total = 0;
  for (int w : weights) total += w;
  assert(total == 8);
  return total;
}

// rules: STN-71, STN-99, SLV-187
// expect: stone: not silver: assertion
void wrong_total() {
  static constexpr Scores weights{4, 1};
  int total = 0;
  for (int w : weights) total += w;
  assert(total == 4);
}

// rules: STN-71, STN-22
// expect: not-stone
bool dynamic(int x) {
  static const Scores items{x};
  return items.size() != 0;
}

// rules: STN-71, STN-22
// expect: not-stone
bool writable() {
  static Scores items{3};
  return items.size() == 1;
}

int n = 0;

// rules: STN-71, STN-22
// expect: not-stone
bool pointers() {
  static constexpr std::initializer_list<int*> items{&n};
  return items.size() == 1;
}

// rules: STN-71, STN-22
// expect: not-stone
bool per_thread() {
  static thread_local const Scores values{1};
  return values.size() == 1;
}

// rules: STN-71, STN-22
// expect: not-stone
bool reference() {
  static constexpr Scores values{1, 2};
  for (const int& v : values)
    if (v == 1) return true;
  return false;
}

// rules: STN-71, STN-22
// expect: not-stone
bool identity() {
  static constexpr Scores a{1, 2};
  static constexpr Scores b{1, 2};
  return a.begin() == b.begin();
}
