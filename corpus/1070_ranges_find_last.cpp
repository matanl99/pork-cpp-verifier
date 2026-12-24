// std::ranges::find_last, find_last_if and find_last_if_not ([alg.find.last])
// are trusted std functions (built-in trust): each reads its range and returns the
// subrange from the last match to the end, which borrows the range as the
// iterator of std::ranges::find does. The predicate shall only read
// (STN-189).

#include <algorithm>
#include <array>
#include <vector>

// rules: STN-189
// expect: stone: assuming
int last_match(const std::array<int, 4>& a, int x) {
  auto r = std::ranges::find_last(a, x);
  return r.empty() ? 0 : 1;
}
// rules: STN-189
// expect: stone: assuming
int last_positive(const std::array<int, 4>& a) {
  auto r = std::ranges::find_last_if(a, [](int v) { return v > 0; });
  return static_cast<int>(r.size());
}
// rules: STN-189
// expect: stone: assuming
int last_not_zero(const std::vector<int>& v) {
  auto r = std::ranges::find_last_if_not(v, [](int e) { return e == 0; });
  return static_cast<int>(r.size());
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]'
bool used_after_push(std::vector<int>& v, int x) {
  auto r = std::ranges::find_last(v, x);
  v.push_back(1);
  return r.empty();
}
// rules: STN-189
// expect: not-stone: calls std::ranges::find_last_if with 'lambda at line
bool writing_predicate(std::vector<int>& v) {
  auto r = std::ranges::find_last_if(v, [](int& e) {
    e = 0;
    return true;
  });
  return r.empty();
}
