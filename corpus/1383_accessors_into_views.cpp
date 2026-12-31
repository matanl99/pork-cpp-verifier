// std-trust: builtin
// STN-21: an accessor's result on a non-const object is a read when a std
// constructor gets it as a pointer to const (std::string_view{b.data(), n},
// std::string(a.data(), n)), and std::make_reverse_iterator(it) is a
// position in what it points into, followed to its use as std::next is.
#include <algorithm>
#include <array>
#include <iostream>
#include <iterator>
#include <string>
#include <string_view>
#include <vector>

// rules: STN-21, STN-170
// expect: stone: assuming
void print_prefix(std::vector<char>& b) { std::cout << std::string_view{b.data(), 2} << '\n'; }

// rules: STN-21
// expect: stone: assuming
std::size_t prefix_and_size(std::array<char, 16>& a) { return std::string_view{a.data()}.size() + a.size(); }

// rules: STN-21
// expect: stone: assuming
std::size_t copy_and_first(std::array<char, 16>& a) {
  return std::string(a.data(), 3).size() + static_cast<std::size_t>(a[0]);
}

// rules: STN-21
// expect: stone: assuming
void print_backwards(std::vector<int>& v) {
  std::ostream_iterator<int> out(std::cerr, ";");
  std::copy(std::make_reverse_iterator(v.end()), std::make_reverse_iterator(v.begin()), out);
}

// A statement that writes through reverse positions: the loan model
// follows the writes.
// rules: STN-21, STN-77
// expect: stone: assuming
void sort_descending(std::vector<int>& v) { std::sort(std::make_reverse_iterator(v.end()), std::make_reverse_iterator(v.begin())); }

// --- Rejected ---

// fill_n writes v.back() through the reverse position while the
// expression reads v.
// rules: STN-20
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::end' modifies its arguments
int write_back_and_read(std::vector<int>& v) {
  return v[0] + static_cast<int>(std::fill_n(std::make_reverse_iterator(v.end()), 1, 7) -
                                 std::make_reverse_iterator(v.end()));
}

// A write through data() is still a write.
// rules: STN-20
// expect: not-stone: side effect inside expression: =
int write_through_data(std::vector<char>& b) { return b[0] + (*b.data() = 'x'); }
