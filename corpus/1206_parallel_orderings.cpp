// std-trust: builtin
// STN-204: std::merge, std::inplace_merge, std::is_heap and
// std::is_heap_until with an execution policy call their comparison in
// several threads at once (or interleaved under unseq). The comparison
// follows STN-204 (a), (b) and (d), the ranges (c); without one, only
// scalar elements (a built-in <).
#include <algorithm>
#include <cstdio>
#include <execution>
#include <functional>
#include <string>
#include <vector>

struct Key {
  // rules: STN-1
  // expect: stone
  bool operator<(const Key& other) const { return v < other.v; }
  int v;
};

// rules: STN-1
// expect: stone
bool ascending(int a, int b) { return a < b; }

// rules: STN-1
// expect: stone: assuming output puts
bool chatty(int a, int b) {
  std::puts("compare");
  return a < b;
}

// rules: STN-204
// expect: unseq_merge_lambda: stone: assuming strict weak order 'lambda at line
bool unseq_merge_lambda() {
  std::vector<int> c{1, 2, 2, 2, 3};
  std::inplace_merge(std::execution::unseq, c.begin(), c.begin() + 3, c.end(),
                     [](const auto& x, const auto& y) { return x < y; });
  return c[0] == 1;
}

// rules: STN-204
// expect: par_merge_scalars: stone: assuming
bool par_merge_scalars() {
  std::vector<int> c{1, 3, 2, 4};
  std::inplace_merge(std::execution::par, c.begin(), c.begin() + 2, c.end());
  return c[1] == 2;
}

// rules: STN-204
// expect: par_merge_own_less: not-stone: calls std::inplace_merge with an execution policy and no comparison over elements of type Key: only a built-in < runs in several threads at once; give a lambda (STN-204)
bool par_merge_own_less() {
  std::vector<Key> c{{1}, {3}, {2}};
  std::inplace_merge(std::execution::par, c.begin(), c.begin() + 2, c.end());
  return true;
}

// rules: STN-204
// expect: merge_by_function: stone: assuming strict weak order 'ascending'
bool merge_by_function() {
  std::vector<int> a{1, 3}, b{2, 4}, out(4);
  std::merge(std::execution::par_unseq, a.begin(), a.end(), b.begin(), b.end(), out.begin(), ascending);
  return out[0] == 1;
}

// rules: STN-204
// expect: merge_by_chatty: not-stone: calls std::merge with 'chatty', which runs in several threads at once and does input or output ('puts') (STN-204)
bool merge_by_chatty() {
  std::vector<int> a{1, 3}, b{2, 4}, out(4);
  std::merge(std::execution::par, a.begin(), a.end(), b.begin(), b.end(), out.begin(), chatty);
  return true;
}

// rules: STN-204
// expect: heap_counting: not-stone: calls std::is_heap with an execution policy and a lambda that writes 'n', captured by reference: the calls in other threads write it too (STN-204)
bool heap_counting() {
  std::vector<int> c{3, 2, 1};
  int n = 0;
  return std::is_heap(std::execution::par, c.begin(), c.end(), [&n](int x, int y) {
    ++n;
    return x < y;
  });
}

// rules: STN-204
// expect: heap_std_less: not-stone: calls std::is_heap with an execution policy and a function object: only a lambda or the name of a function (STN-204)
bool heap_std_less() {
  std::vector<int> c{3, 2, 1};
  return std::is_heap(std::execution::par, c.begin(), c.end(), std::less<>{});
}

// rules: STN-204
// expect: heap_strings: not-stone: calls std::is_heap with an execution policy and no comparison over elements of type std::basic_string<char>
bool heap_strings() {
  std::vector<std::string> c{"b", "a"};
  return std::is_heap(std::execution::par, c.begin(), c.end());
}

// rules: STN-204
// expect: heap_until_lambda: stone: assuming strict weak order 'lambda at line
long heap_until_lambda() {
  std::vector<int> c{3, 2, 1};
  auto it = std::is_heap_until(std::execution::par, c.begin(), c.end(), [](int x, int y) { return x < y; });
  return it - c.begin();
}

// Other algorithms with a policy stay refused.
// rules: STN-204
// expect: sort_par: not-stone: calls std::sort with an execution policy other than std::execution::seq
void sort_par(std::vector<int>& v) {
  std::sort(std::execution::par, v.begin(), v.end());
}
