// STN-191: the length of a std::array<T, N> is in its type, so a reversed
// range of one std::array is undefined in every run, as for a built-in
// array: end() before begin() in any spelling (member, cbegin/cend, free
// std::begin/std::end, a constant step, a.data(), a read-only local) is
// rejected. Forward and empty ranges, N = 0 and rbegin()/rend() are Stone.

#include <algorithm>
#include <array>
#include <iterator>
#include <vector>

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0: the end lies before the start
bool members(const std::array<int, 4>& a, int x) { return std::find(a.end(), a.begin(), x) != a.begin(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0
bool const_members(const std::array<int, 4>& a, int x) { return std::find(a.cend(), a.cbegin(), x) != a.cbegin(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0
bool free_functions(const std::array<int, 4>& a, int x) {
  return std::find(std::end(a), std::begin(a), x) != std::end(a);
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
bool stepped(const std::array<int, 4>& a, int x) { return std::find(a.begin() + 3, a.begin() + 1, x) != a.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0
bool through_locals(const std::array<int, 4>& a, int x) {
  auto e = a.end();
  auto b = a.begin();
  return std::find(e, b, x) != b;
}
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0
bool end_and_data(const std::array<int, 4>& a, int x) { return std::find(a.end(), a.data(), x) != a.end(); }
// rules: STN-191
// expect: not-stone: calls std::vector::vector with a range of 'a' from element 4 to element 0
std::size_t constructor(const std::array<int, 4>& a) {
  std::vector<int> v(a.end(), a.begin());
  return v.size();
}

// rules: STN-191
// expect: stone: assuming
bool forward(const std::array<int, 4>& a, int x) { return std::find(a.begin() + 1, a.end() - 1, x) != a.end(); }
// rules: STN-191
// expect: stone: assuming
bool empty_range(const std::array<int, 4>& a, int x) { return std::find(a.end(), a.end(), x) != a.end(); }
// rules: STN-191
// expect: stone: assuming
bool no_elements(const std::array<int, 0>& a, int x) { return std::find(a.end(), a.begin(), x) != a.end(); }
// rules: STN-191
// expect: stone: assuming
bool backwards(const std::array<int, 4>& a, int x) { return std::find(a.rbegin(), a.rend(), x) != a.rend(); }
