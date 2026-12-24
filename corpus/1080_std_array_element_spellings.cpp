// STN-191: `&a.at(k)` and `&std::get<k>(a)` with a constant k < N are
// element k of a std::array, as `&a[k]` is: a reversed range written with
// them is rejected, also on a class derived from std::array. A class that
// declares its own at() is not followed.

#include <algorithm>
#include <array>
#include <cstddef>
#include <memory>
#include <tuple>

using A4 = std::array<int, 4>;
struct Derived : A4 {};

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool at_then_begin(const A4& a) { return std::find(&a.at(3), a.begin(), 1) != a.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 0
bool get_then_begin(const A4& a) { return std::find(&std::get<3>(a), a.begin(), 1) != a.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'd' from element 3 to element 0
bool derived_at_then_begin(const Derived& d) { return std::find(&d.at(3), d.begin(), 1) != d.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'd' from element 3 to element 0
bool derived_get_then_begin(const Derived& d) { return std::find(&std::get<3>(d), d.begin(), 1) != d.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 2 to element 1
bool addressof_at(const A4& a) { return std::find(std::addressof(a.at(2)), &a[1], 1) != a.end(); }

// rules: STN-191
// expect: stone: assuming
bool at_forward(const A4& a) { return std::find(&a.at(1), &a.at(3), 1) != a.end(); }
// rules: STN-191
// expect: stone: assuming
bool get_to_end(const A4& a) { return std::find(&std::get<0>(a), a.end(), 1) != a.end(); }
