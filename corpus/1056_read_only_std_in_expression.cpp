// STN-21: a std call that only reads through its pointer arguments
// (std::find, std::find_if, std::accumulate, a range constructor) is no call
// with a side effect, and the accessors whose pointers go into it
// (`a.data()`, `a.data() + a.size()`) or into == and != change nothing. Next
// to them a write is allowed to a local or value parameter that nothing
// borrows and no call names. A write the calls may reach stays rejected.

#include <algorithm>
#include <array>
#include <numeric>
#include <vector>

// rules: STN-21
// expect: stone: assuming
int found_then_count(std::array<int, 2>& a, int k) {
  return (std::find_if(a.data(), a.data() + a.size(), [](int v) { return v > 0; }) != a.data() + a.size() ? 1 : 0) +
         k++;
}
// rules: STN-21
// expect: stone: assuming
int sum_then_count(std::array<int, 2>& a, int k) { return std::accumulate(a.data(), a.data() + a.size(), 0) + k++; }
// rules: STN-21
// expect: stone: assuming
int sum_and_first(std::array<int, 2>& a) { return std::accumulate(a.data(), a.data() + a.size(), 0) + a[0]; }
// rules: STN-21
// expect: stone: assuming
bool has_zero(std::array<int, 4>& a) { return std::find(a.data(), a.data() + a.size(), 0) != a.data() + a.size(); }
// rules: STN-21
// expect: stone: assuming
int vector_sum(std::vector<int>& v, int k) { return std::accumulate(v.data(), v.data() + v.size(), 0) + k++; }

// The data() calls only read (a.data() + a.size() goes to accumulate); the
// assignment is the side effect.
// rules: STN-21
// expect: not-stone: side effect inside expression: = (only a local variable or value parameter of arithmetic type may change
int sum_and_write(std::array<int, 2>& a) { return std::accumulate(a.data(), a.data() + a.size(), 0) + (a[0] = 3); }
// rules: STN-21
// expect: not-stone: side effect inside expression: ++ (only a local variable or value parameter of arithmetic type may change
int sum_and_reference(std::array<int, 2>& a, int& r) { return std::accumulate(a.data(), a.data() + a.size(), 0) + r++; }
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'std::array<int, 4>::data' modifies its arguments
int fill_and_read(std::array<int, 4>& a) { return (std::fill_n(a.data(), 2, 7) != a.data()) + a[0]; }
// rules: STN-21
// expect: not-stone: calls std::find_if with 'lambda at line
int found_by_writer(std::array<int, 2>& a, int k) {
  return (std::find_if(a.data(), a.data() + a.size(), [](int& v) { v = 0; return true; }) != a.data() ? 1 : 0) + k++;
}
