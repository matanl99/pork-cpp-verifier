// pork-args: --silver
// std-trust: builtin
//
// A local std::initializer_list as its length and its backing array.

#include <cassert>
#include <initializer_list>

// rules: SLV-187
// expect: silver: assuming
int sum() {
  const std::initializer_list<int> l{1, 2, 3};
  int t = 0;
  for (int x : l) t += x;
  const bool ok = t == 6 && l.size() == 3 && *l.begin() == 1 && *(l.end() - 1) == 3;
  assert(ok);
  return t;
}

// rules: SLV-187
// expect: stone: not silver: dereference failure: pointer outside object bounds
int past_end() {
  const std::initializer_list<int> l{1, 2, 3};
  return *(l.begin() + 3);
}

// rules: SLV-187
// expect: stone: not silver: dereference failure: pointer outside object bounds
int moved(int k) {
  const std::initializer_list<int> l{1, 2, 3};
  return *(l.begin() + k);
}

// rules: SLV-187
// expect: stone: not silver (not supported): cannot translate to C: std::initializer_list parameter
int size_of_a_parameter(std::initializer_list<int> l) {
  return static_cast<int>(l.size());
}
