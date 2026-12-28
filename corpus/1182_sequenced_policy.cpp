// std-trust: builtin
//
// STN-79, STN-204: under std::execution::seq a std algorithm calls its
// function in the calling thread, one call at a time ([algorithms.parallel.exec]):
// a lambda is allowed as without the policy, and the roles are the policy
// lines of summaries/std.txt. Any other policy (par, unseq, par_unseq) is
// refused for the algorithms that STN-204 does not check.

#include <algorithm>
#include <execution>
#include <vector>

struct Mark {
  int v;
  // rules: STN-1
  // expect: stone
  bool operator<(const Mark& o) const { return v < o.v; }
};

// rules: STN-79, STN-77
// expect: stone: std::inplace_merge
bool merge_halves_in_place() {
  std::vector<int> c{1, 2, 2, 2, 3};
  std::inplace_merge(std::execution::seq, c.begin(), c.begin() + 3, c.end(),
                     [](const auto& x, const auto& y) { return x < y; });
  return c[0] == 1;
}

// rules: STN-79, STN-77
// expect: stone: std::merge
bool merge_two_sequenced() {
  std::vector<int> a{1, 2};
  std::vector<int> b{2, 3};
  std::vector<int> o(4);
  auto r = std::merge(std::execution::seq, a.begin(), a.end(), b.begin(), b.end(), o.begin(),
                      [](int x, int y) { return x < y; });
  return r == o.end();
}

// rules: STN-79, STN-77
// expect: stone: std::is_heap
bool heap_sequenced() {
  std::vector<int> c{5, 1, 3};
  return std::is_heap(std::execution::seq, c.begin(), c.end(), [](const auto& x, const auto& y) { return x < y; });
}

// rules: STN-79, STN-77
// expect: stone: std::is_heap_until
bool heap_until_sequenced() {
  std::vector<Mark> c{{5}, {1}, {3}};
  return std::is_heap_until(std::execution::seq, c.begin(), c.end()) == c.end();
}

// The roles hold as without the policy.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 2 and 6 of 'std::merge' may point into the same object ('a[*]')
bool merge_sequenced_into_input() {
  std::vector<int> a{1, 2, 0, 0};
  std::vector<int> b{2, 3};
  auto r = std::merge(std::execution::seq, a.begin(), a.begin() + 2, b.begin(), b.end(), a.begin());
  return r == a.end();
}

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::inplace_merge' is 'c[*]' to 'd[*]'
bool merge_in_place_mixed() {
  std::vector<int> c{1, 3, 2, 4};
  std::vector<int> d{1};
  std::inplace_merge(std::execution::seq, c.begin(), d.begin(), c.end());
  return c[0] == 1;
}

// rules: STN-77
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]' and is used later
bool heap_until_then_grow() {
  std::vector<int> c{5, 1, 3};
  auto r = std::is_heap_until(std::execution::seq, c.begin(), c.end());
  c.push_back(1);
  return r == c.end();
}

// unseq may interleave the calls in the calling thread: STN-204 checks the
// comparison as for par (a lambda that writes nothing it shares).
// rules: STN-204
// expect: stone: assuming
bool merge_in_place_unsequenced() {
  std::vector<int> c{1, 2, 2, 2, 3};
  std::inplace_merge(std::execution::unseq, c.begin(), c.begin() + 3, c.end(),
                     [](const auto& x, const auto& y) { return x < y; });
  return c[0] == 1;
}

// Without a lambda, the element's own operator< would run in several threads.
// rules: STN-204
// expect: not-stone: calls std::inplace_merge with an execution policy and no comparison over elements of type Mark: only a built-in < runs in several threads at once
bool merge_in_place_parallel() {
  std::vector<Mark> c{{1}, {3}, {2}, {4}};
  std::inplace_merge(std::execution::par, c.begin(), c.begin() + 2, c.end());
  return c[0].v == 1;
}

// The elements are ints: a built-in < calls no code.
// rules: STN-204
// expect: stone: assuming
bool heap_parallel_unsequenced() {
  std::vector<int> c{5, 1, 3};
  return std::is_heap(std::execution::par_unseq, c.begin(), c.end());
}

// rules: STN-204
// expect: not-stone: calls std::sort with an execution policy other than std::execution::seq
void sort_parallel(std::vector<int>& v) {
  std::sort(std::execution::par, v.begin(), v.end());
}
