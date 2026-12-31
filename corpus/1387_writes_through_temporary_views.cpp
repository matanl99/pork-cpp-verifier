// std-trust: builtin
// STN-109: a temporary std view (std::span, std::ranges::subrange) borrows
// what it was made from. A std call that writes its argument writes there,
// so inside an expression that reads the same object it is a side effect.
// A std call that only reads the view, or the same write as a statement,
// is fine.
#include <algorithm>
#include <array>
#include <ranges>
#include <span>
#include <vector>

// --- Rejected ---

// ranges::fill writes v[1] while the expression reads v[1].
// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'std::ranges::__fill_fn::operator()<std::ranges::subrange<__gnu_cxx::__normal_iterator<int *, std::vector<int>>>, int>' may write through a reference, pointer or view held by a temporary
int subrange_write_and_read(std::vector<int>& v) {
  return v[1] + static_cast<int>(std::ranges::fill(std::ranges::subrange(v.begin() + 1, v.end()), 9) - v.begin());
}

// rules: STN-109
// expect: not-stone: side effect inside expression: call to 'std::ranges::__fill_fn::operator()<std::span<int>, int>' may write through a reference, pointer or view held by a temporary
int span_write_and_read(std::vector<int>& v) {
  return v[1] + static_cast<int>(std::ranges::fill(std::span<int>(v), 9) - std::span<int>(v).begin());
}

// --- Still stone ---

// rules: STN-109, STN-21
// expect: stone: assuming
int subrange_count_and_read(std::vector<int>& v) {
  return v[1] + static_cast<int>(std::ranges::count(std::ranges::subrange(v.begin(), v.end()), 9));
}

// rules: STN-109
// expect: stone: assuming
bool span_sorted_and_read(std::vector<int>& v) { return std::ranges::is_sorted(std::span<int>(v)) && v[0] == 2; }

// rules: STN-109
// expect: stone: assuming
void subrange_fill_statement(std::vector<int>& v) { std::ranges::fill(std::ranges::subrange(v.begin() + 1, v.end()), 9); }

// rules: STN-109
// expect: stone: assuming
void span_sort_statement(std::array<int, 5>& a) { std::ranges::sort(std::span<int>(a)); }
