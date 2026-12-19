// STN-227, STN-95: a push_back on a local vector whose size is below a
// known capacity does not reallocate: a reference to an element stays
// valid, iterators do not.
// std-trust: builtin

#include <vector>

// ---- allowed

// rules: STN-227
// expect: stone: assuming
int second_fits() {
  std::vector<int> a;
  a.reserve(2);
  a.push_back(7);
  int& x = a[0];
  a.push_back(9);
  return x;
}
// rules: STN-227
// expect: stone: assuming
int two_more_fit() {
  std::vector<int> a;
  a.reserve(3);
  a.emplace_back(1);
  const int& x = a[0];
  a.push_back(2);
  a.emplace_back(3);
  return x;
}
// A larger reserve later raises the bound.
// rules: STN-227
// expect: stone: assuming
int reserved_again() {
  std::vector<int> a;
  a.reserve(1);
  a.push_back(1);
  a.reserve(4);
  int& x = a[0];
  a.push_back(2);
  a.push_back(3);
  return x;
}

// ---- rejected

// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int cleared() {
  std::vector<int> a;
  a.reserve(2);
  a.push_back(7);
  int& x = a[0];
  a.clear();
  return x;
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int capacity_reached() {
  std::vector<int> a;
  a.reserve(1);
  a.push_back(7);
  int& x = a[0];
  a.push_back(9);
  return x;
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int without_reserve() {
  std::vector<int> a;
  a.push_back(7);
  int& x = a[0];
  a.push_back(9);
  return x;
}
// The past-the-end iterator is invalidated even without reallocation.
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'e' borrows 'a[*]' and is used later
int end_kept() {
  std::vector<int> a;
  a.reserve(4);
  a.push_back(7);
  auto e = a.end();
  a.push_back(9);
  return static_cast<int>(e - a.begin());
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int reserve_not_constant(int n) {
  std::vector<int> a;
  a.reserve(n);
  a.push_back(1);
  int& x = a[0];
  a.push_back(2);
  return x;
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int after_shrink() {
  std::vector<int> a;
  a.reserve(4);
  a.push_back(1);
  a.shrink_to_fit();
  int& x = a[0];
  a.push_back(2);
  return x;
}
// The second push_back in the expression exceeds the capacity.
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int two_in_one_expression() {
  std::vector<int> a;
  a.reserve(2);
  a.push_back(1);
  int& x = a[0];
  (a.push_back(2), a.push_back(3));
  return x;
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int in_a_loop(int n) {
  std::vector<int> a;
  a.reserve(8);
  a.push_back(1);
  int& x = a[0];
  for (int i = 0; i < n; ++i) a.push_back(i);
  return x;
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int through_alias() {
  std::vector<int> a;
  a.reserve(4);
  std::vector<int>& w = a;
  a.push_back(1);
  int& x = a[0];
  w.push_back(2);
  return x;
}
// rules: STN-227
// expect: not-stone: loans: changes 'a' while 'x' borrows 'a[*]' and is used later
int after_swap() {
  std::vector<int> a;
  std::vector<int> b;
  a.reserve(4);
  a.push_back(1);
  int& x = a[0];
  a.swap(b);
  a.push_back(2);
  return x;
}
