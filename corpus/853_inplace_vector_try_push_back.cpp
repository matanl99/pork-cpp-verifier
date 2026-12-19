// std-trust: builtin
// std: c++26
//
// try_push_back and try_emplace_back of a std::inplace_vector: their
// optional reference result may be discarded or tested, not kept.

#include <inplace_vector>

// rules: STN-240
// expect: stone: assuming
bool fill(int x) {
  std::inplace_vector<int, 2> v;
  v.try_push_back(x);
  if (!v.try_emplace_back(x)) return false;
  v.try_push_back(v[0]);
  return !v.try_push_back(x).has_value();
}

// rules: STN-240
// expect: not-stone: local variable 'r' has type optional<int &>
int keeps_the_result() {
  std::inplace_vector<int, 4> v{1};
  auto r = v.try_push_back(2);
  return r ? *r : 0;
}

// rules: STN-240
// expect: not-stone: expression of type const std::optional<int &>
int dereferences_the_result() {
  std::inplace_vector<int, 4> v{1};
  return *v.try_push_back(2);
}

// rules: STN-240
// expect: not-stone: loans: changes 'v' while 'a' borrows 'v[*]'
int reference_held_over_it() {
  std::inplace_vector<int, 4> v{1};
  int& a = v[0];
  v.try_push_back(2);
  return a;
}
