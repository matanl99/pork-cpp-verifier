// std-trust: builtin
#include <algorithm>
#include <array>
#include <span>

// A std::array iterator can be a pointer. Its offset is built-in arithmetic.
// rules: STN-39, STN-78
// expect: stone: assuming std::array::begin, std::copy_n
void copy_part(std::span<char> out, std::array<char, 8> src, int from) {
  std::copy_n(src.begin() + from, 4, out.begin());
}

// rules: STN-39, STN-78
// expect: stone: assuming std::array::end, std::copy_n
void copy_tail(std::span<char> out, std::array<char, 8> src) {
  std::copy_n(src.end() - 4, 4, out.begin());
}

// rules: STN-77, STN-78
// expect: not-stone: may point into the same object
void copy_overlap(std::array<char, 8>& src) {
  std::copy_n(src.begin() + 1, 4, src.begin() + 2);
}

// rules: STN-39, STN-78
// expect: stone: assuming std::array::begin, std::copy_n
void copy_part_reversed(std::span<char> out, std::array<char, 8> src, int from) {
  std::copy_n(from + src.begin(), 4, out.begin());
}

// rules: STN-39, STN-78
// expect: stone: assuming std::array::begin, std::copy_n
void copy_ref(std::span<char> out, std::array<char, 8>& src, int from) {
  std::copy_n(src.begin() + from, 4, out.begin());
}

// rules: STN-39, STN-78
// expect: stone: assuming std::array::begin
void fill_tail(std::array<char, 8>& a, int i) {
  std::fill(a.begin() + i, a.end(), 'x');
}

// rules: STN-39
// expect: stone: assuming std::array::begin
char read_at(std::array<char, 8>& a, int i) { return *(a.begin() + i); }

// rules: STN-39
// expect: stone: assuming std::array::begin
void write_at(std::array<char, 8>& a, int i) { *(a.begin() + i) = 'x'; }

// rules: STN-39
// expect: stone: assuming std::array::begin
void increment_at(std::array<char, 8>& a, int i) { ++*(a.begin() + i); }

// rules: STN-39
// expect: stone
void set_both(char& x, char& y) { x = 'x'; y = 'y'; }

// rules: STN-39
// expect: not-stone: may be the same object
void alias_pair(std::array<char, 8>& a, int i, int j) {
  set_both(*(a.begin() + i), *(a.begin() + j));
}

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering
void copy_data(std::span<char> out, std::array<char, 8>& src, int n) {
  std::copy_n(src.data() + n, 4, out.begin());
}
