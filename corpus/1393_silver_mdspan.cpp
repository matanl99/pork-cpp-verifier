// pork-args: --silver
//
// SLV-239: a std::mdspan with layout_right or layout_left over data() of a
// std::span, std::vector or std::array, or over a C array. The extents
// must fit in the elements from the pointer on, and each index must be
// below its extent.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <mdspan>
#include <span>
#include <vector>

// rules: SLV-239
// expect: silver: assuming
int corner(std::span<const int> s) {
  if (s.size() < 4) return 0;
  std::mdspan m(s.data(), 2, 2);
  return m[1, 1] % 100;
}

// The item's form: the mdspan is made before the size is checked, so a
// span shorter than four elements breaks the constructor's precondition.
// rules: SLV-239
// expect: stone: not silver (error): precondition of 'std::mdspan::mdspan': [p, p + required_span_size()) is an accessible range
int corner_unchecked(std::span<const int> s) {
  std::mdspan m(s.data(), 2, 2);
  return s.size() >= 4 ? m[1, 1] % 100 : 0;
}

// layout_right: m[1, 0] of 2 x 3 is element 3. layout_left: element 1.
// rules: SLV-239
// expect: silver: assuming
int row_major() {
  std::array<int, 6> a{10, 11, 12, 13, 14, 15};
  std::mdspan<int, std::extents<std::size_t, 2, 3>> m(a.data());
  return 100 / (m[1, 0] - 12);
}

// rules: SLV-239
// expect: stone: not silver (error): division by zero
int column_major() {
  std::array<int, 6> a{10, 11, 12, 13, 14, 15};
  std::mdspan<int, std::extents<std::size_t, 2, 3>, std::layout_left> m(a.data());
  return 100 / (m[1, 0] - 11);
}

// A write through the mdspan is a write to the span's element.
// rules: SLV-239
// expect: silver: assuming
int written(std::span<int> s) {
  if (s.size() < 6) return 0;
  std::mdspan m(s.data(), 2, 3);
  m[0, 2] = 7;
  return 100 / (s[2] - 6);
}

// rules: SLV-239
// expect: stone: not silver (error): precondition of 'std::mdspan::operator[]': every index is less than its extent
int any_row(std::span<const int> s, int i) {
  if (s.size() < 6) return 0;
  std::mdspan<const int, std::extents<int, 2, 3>> m(s.data());
  return m[i, 0] % 100;
}

// rules: SLV-239
// expect: silver: assuming
int checked_row(std::span<const int> s, int i) {
  if (s.size() < 6) return 0;
  std::mdspan<const int, std::extents<int, 2, 3>> m(s.data());
  if (i < 0 || i >= m.extent(0)) return 0;
  return m[i, 2] % 100;
}

// rules: SLV-239
// expect: silver: assuming
int row_sum(const std::vector<int>& v, std::size_t r) {
  if (v.size() < 12) return 0;
  std::mdspan m(v.data(), 3, 4);
  if (r >= m.extent(0)) return 0;
  int t = 0;
  for (std::size_t j = 0; j < m.extent(1); ++j) t += m[r, j] % 8;
  return t;
}

// An extent the caller picks must fit: rows * cols <= size().
// rules: SLV-239
// expect: stone: not silver (error): precondition of 'std::mdspan::mdspan': [p, p + required_span_size()) is an accessible range
int shaped(std::span<const int> s, std::size_t rows, std::size_t cols) {
  if (rows == 0 || cols == 0) return 0;
  std::mdspan m(s.data(), rows, cols);
  return m[0, 0] % 100;
}

// rules: SLV-239
// expect: silver: assuming
int shaped_checked(std::span<const int> s, std::size_t rows, std::size_t cols) {
  if (rows == 0 || cols == 0 || cols > s.size() / rows) return 0;
  std::mdspan m(s.data(), rows, cols);
  return static_cast<int>(m.size()) + m[rows - 1, cols - 1] % 100;
}

// A negative extent is not representable as the index type size_t.
// rules: SLV-239
// expect: stone: not silver (error): precondition of 'std::mdspan::mdspan': an extent is representable as index_type
int negative_extent(std::span<const int> s, int n) {
  if (s.size() < 4 || n > 2) return 0;
  std::mdspan m(s.data(), n, 2);
  return m.empty() ? 0 : 1;
}

// A C array, with an offset k: k + 2 * 2 <= 6.
// rules: SLV-239
// expect: silver: assuming
int tail_block() {
  int d[6] = {1, 2, 3, 4, 5, 6};
  std::mdspan<int, std::extents<std::size_t, 2, 2>> m(d + 2);
  return 100 / (m[1, 1] - 5);
}
