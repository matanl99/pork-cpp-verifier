// pork-args: --silver
// std-trust: builtin
#include <cstddef>
#include <pork/annotations.hpp>
#include <vector>

// rules: SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int stable(const std::vector<int>& v) {
  const auto n = v.size();
  int result = n == 0 ? 1 : 0;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT(v.size() == n);
    result += i;
  }
  return result;
}

struct Paths {
  std::vector<int> samples;
};

// rules: SLV-125
// expect: silver: assuming std::vector::back
int growing() {
  Paths paths;
  paths.samples.push_back(1);
  for (int i = 0; i < 3; ++i) {
    PORK_LOOP_INVARIANT(paths.samples.size() == static_cast<std::size_t>(i + 1) &&
                        paths.samples.size() > 0);
    paths.samples.push_back(i);
  }
  return paths.samples.back();
}

// True initially, false on the second round.
// rules: SLV-125
// expect: stone: not silver (error): loop invariant
int stale() {
  std::vector<int> v;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT(v.size() == 0);
    v.push_back(i);
  }
  return v.back();
}

// rules: SLV-125
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
int counted(const std::vector<int>& v) {
  int ones = 0;
  for (std::size_t k = 0; k < v.size(); ++k) {
    PORK_LOOP_INVARIANT(k < v.size() && ones >= 0);
    if (v[k] == 1 && ones < 10) ++ones;
  }
  return ones;
}

struct Other {
  // rules: SLV-125
  // expect: silver
  int size() const { return 1; }
};

// A const method with the same spelling is still a user call.
// rules: SLV-125
// expect: stone: not silver (not supported yet): Silver does not handle PORK_LOOP_INVARIANT with a side effect
int other_size(const std::vector<int>& v, const Other& other) {
  int n = 0;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT(v.size() == 0 || other.size() == 1);
    n += i;
  }
  return n;
}

// The ordinary checks in the translated condition still run.
// rules: SLV-125
// expect: stone: not silver (error): division by zero
int empty_divisor(const std::vector<int>& v) {
  int n = 0;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT(1 / v.size() <= 1);
    n += i;
  }
  return n;
}

struct Counter {
  int n = 0;

  // rules: SLV-125
  // expect: silver
  int size() {
    n = 1;
    return n;
  }
};

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Counter::size' modifies its arguments
int impostor(const std::vector<int>& v) {
  Counter c;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT(v.size() == 0 && c.size() == 1);
  }
  return c.n;
}

// rules: STN-21
// expect: not-stone: side effect inside expression
int receiver() {
  std::vector<int> v;
  int written = 0;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT((written = 1, v).size() == 0);
  }
  return written;
}

// rules: STN-21
// expect: silver: requires non-null 'p'
int bump(int* p) {
  *p = 1;
  return 1;
}

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'bump' modifies its arguments
int through_pointer(const std::vector<int>& v) {
  int z = 0;
  for (int i = 0; i < 2; ++i) {
    PORK_LOOP_INVARIANT(v.size() == 0 && bump(&z) == 1);
  }
  return z;
}
