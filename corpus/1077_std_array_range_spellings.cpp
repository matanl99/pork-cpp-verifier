// STN-191: every spelling of a position in a std::array names the same
// array: a.begin(), a.end(), a.data(), std::data(a) and `&a[k]` through
// operator[] (also std::addressof(a[k])), and the same on a class derived
// from std::array that runs the std::array's own members. A reversed range
// mixing them is rejected; a forward one is Stone.

#include <algorithm>
#include <array>
#include <iterator>
#include <memory>

using A4 = std::array<int, 4>;
struct Derived : A4 {};

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool element_then_begin(const A4& a) { return std::find(&a[3], a.begin(), 1) != a.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'd' from element 3 to element 0
bool derived_element_then_begin(const Derived& d) { return std::find(&d[3], d.begin(), 1) != d.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'd' from element 4 to element 0
bool derived_end_then_data(const Derived& d) { return std::find(d.end(), d.data(), 1) != d.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 4 to element 0
bool end_then_std_data(const A4& a) { return std::find(a.end(), std::data(a), 1) != a.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
bool addressof_then_element(const A4& a) { return std::find(std::addressof(a[3]), &a[1], 1) != a.end(); }

// rules: STN-191
// expect: stone: assuming
bool elements_forward(const A4& a) { return std::find(&a[1], &a[3], 1) != a.end(); }
// rules: STN-191
// expect: stone: assuming
bool element_to_end(const A4& a) { return std::find(&a[1], a.end(), 1) != a.end(); }
// rules: STN-191
// expect: stone: assuming
bool derived_data_forward(const Derived& d) { return std::find(d.data(), d.end(), 1) != d.end(); }
