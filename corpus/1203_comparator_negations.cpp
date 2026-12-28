// STN-177: the form check reads any number of `!` around a comparison of
// the two parameters, each one negating the operator: !!(a <= b) is
// a <= b, !(a != b) is a == b, !!!(a < b) is a >= b. The result is checked
// as the plain form is, for a sort's comparator and for unique's predicate.
// std-trust: builtin
#include <algorithm>
#include <vector>

struct Item {
  int key;
};

// rules: STN-177
// expect: twice_at_most: not-stone: calls std::sort with the comparator a lambda (!!(a <= b), that is a <= b), which is not a strict weak ordering (STN-177, [alg.sorting])
int twice_at_most(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), [](int a, int b) { return !!(a <= b); });
  return 0;
}

// rules: STN-177
// expect: twice_equal: not-stone: (!!(a == b), that is a == b), which is not a strict weak ordering
int twice_equal(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), [](int a, int b) { return !!(a == b); });
  return 0;
}

// rules: STN-177
// expect: not_differs: not-stone: (!(a != b), that is a == b), which is not a strict weak ordering
int not_differs(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), [](int a, int b) { return !(a != b); });
  return 0;
}

// rules: STN-177
// expect: thrice_less: not-stone: (!!!(a < b), that is a >= b), which is not a strict weak ordering
int thrice_less(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), [](int a, int b) { return !!!(a < b); });
  return 0;
}

// rules: STN-177
// expect: twice_member: not-stone: (!!(a >= b), that is a >= b), which is not a strict weak ordering
int twice_member(std::vector<Item>& v) {
  std::sort(v.begin(), v.end(), [](const Item& a, const Item& b) { return !!(a.key >= b.key); });
  return 0;
}

// rules: STN-177
// expect: not_false: not-stone: (always true), which is not a strict weak ordering
int not_false(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), [](int, int) { return !false; });
  return 0;
}

// !!(a < b) is a < b: assumed.
// rules: STN-177
// expect: twice_less: stone: assuming strict weak order 'lambda at line
int twice_less(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), [](int a, int b) { return !!(a < b); });
  return 0;
}

// rules: STN-177
// expect: unique_twice_less: not-stone: calls std::unique with the predicate a lambda (!!(a < b), that is a < b), which is not an equivalence relation (STN-177, [alg.unique])
int unique_twice_less(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int a, int b) { return !!(a < b); });
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_not_true: not-stone: (always false), which is not an equivalence relation
int unique_not_true(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int, int) { return !true; });
  return static_cast<int>(e - v.begin());
}

// !!(a == b) and !!!(a != b) are a == b: assumed.
// rules: STN-177
// expect: unique_twice_equal: stone: assuming equivalence relation 'lambda at line
int unique_twice_equal(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int a, int b) { return !!(a == b); });
  return static_cast<int>(e - v.begin());
}

// rules: STN-177
// expect: unique_thrice_differs: stone: assuming equivalence relation 'lambda at line
int unique_thrice_differs(std::vector<int>& v) {
  auto e = std::unique(v.begin(), v.end(), [](int a, int b) { return !!!(a != b); });
  return static_cast<int>(e - v.begin());
}
