// std-trust: builtin
#include <algorithm>
#include <execution>
#include <functional>
#include <list>
#include <vector>

// STN-262: std::not_fn(f), f a function of the program that reads its
// parameters, as the predicate argument of a std function: the wrapper
// holds a copy of the function pointer and calls !f(args...)
// ([func.not.fn]). f is a callee, as when it is given directly.

// rules: STN-262
// expect: stone
bool odd_int(const int& x) { return x % 2 != 0; }

// rules: STN-262
// expect: stone: assuming
bool partition_by_not() {
  std::vector<int> c{3, 2, 1, 4};
  auto r = std::partition(c.begin(), c.end(), std::not_fn(odd_int));
  return r == c.begin() + 2;
}

// rules: STN-262
// expect: stone: assuming
bool count_by_not() {
  const std::vector<int> c{3, 2, 1, 4};
  return std::count_if(c.begin(), c.end(), std::not_fn(&odd_int)) == 2;
}

// rules: STN-262
// expect: stone: assuming
bool ranges_find_by_not() {
  const std::vector<int> c{3, 2, 1, 4};
  return std::ranges::find_if(c, std::not_fn(odd_int)) != c.end();
}

// rules: STN-262
// expect: stone
bool equal_int(const int& a, const int& b) { return a == b; }

// rules: STN-262
// expect: stone: assuming
bool adjacent_by_not() {
  const std::vector<int> c{1, 1, 2};
  return std::adjacent_find(c.begin(), c.end(), std::not_fn(equal_int)) != c.end();
}

int counter = 0;

// rules: STN-262
// expect: not-stone: uses variable 'counter' with static storage
bool bump(const int& x) {
  ++counter;
  return x > 0;
}

// rules: STN-262
// expect: not-stone: calls non-stone 'bump'
bool not_fn_of_a_writer() {
  const std::vector<int> c{3};
  return std::count_if(c.begin(), c.end(), std::not_fn(bump)) == 0;
}

// rules: STN-262
// expect: stone
bool less_int(const int& x, const int& y) { return x < y; }

// The negation of a strict weak ordering is none: sorting by it is
// undefined ([alg.sorting]).
// rules: STN-262
// expect: not-stone: expression of type _Not_fn
bool sort_by_not() {
  std::vector<int> c{3, 2};
  std::sort(c.begin(), c.end(), std::not_fn(less_int));
  return c[0] == 3;
}

// rules: STN-262
// expect: not-stone: local variable 'g' has type _Not_fn
bool not_fn_in_a_local() {
  const std::vector<int> c{3, 2};
  auto g = std::not_fn(odd_int);
  return std::count_if(c.begin(), c.end(), g) == 1;
}

// rules: STN-262
// expect: not-stone: expression of type _Not_fn
bool not_fn_called() { return std::not_fn(odd_int)(3); }

// rules: STN-262
// expect: not-stone: lambda argument of 'std::not_fn'
bool not_fn_of_a_lambda() {
  const std::vector<int> c{3};
  return std::count_if(c.begin(), c.end(), std::not_fn([](int x) { return x > 0; })) == 0;
}

// rules: STN-262, STN-204
// expect: not-stone: calls std::count_if with an execution policy and a function object
bool not_fn_in_parallel() {
  const std::vector<int> c{3, 2};
  return std::count_if(std::execution::par, c.begin(), c.end(), std::not_fn(odd_int)) == 1;
}

// The predicate of unique, unique_copy, is_permutation and list::unique
// shall be an equivalence relation ([alg.unique], [alg.is.permutation],
// [list.ops]); the negation of one is irreflexive, never one.
// rules: STN-262
// expect: not-stone: expression of type _Not_fn
int unique_by_not() {
  std::vector<int> v{1, 1, 2};
  auto e = std::unique(v.begin(), v.end(), std::not_fn(equal_int));
  return static_cast<int>(e - v.begin());
}

// rules: STN-262
// expect: not-stone: expression of type _Not_fn
bool ranges_unique_by_not() {
  std::vector<int> v{1, 1, 2};
  return std::ranges::unique(v, std::not_fn(equal_int)).empty();
}

// rules: STN-262
// expect: not-stone: expression of type _Not_fn
bool permutation_by_not() {
  const std::vector<int> a{1, 2};
  const std::vector<int> b{2, 1};
  return std::is_permutation(a.begin(), a.end(), b.begin(), b.end(), std::not_fn(equal_int));
}

// rules: STN-262
// expect: not-stone: expression of type _Not_fn
int list_unique_by_not() {
  std::list<int> l{1, 1};
  l.unique(std::not_fn(equal_int));
  return 0;
}
