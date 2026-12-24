// STN-191: two std::array bases of one object are two arrays. A range whose
// start is in one and whose end is in the other is undefined whatever the
// order: the end is not reached from the start
// ([iterator.requirements.general]). Within one base the order decides.
// std-trust: builtin

#include <algorithm>
#include <array>

using A4 = std::array<int, 4>;
using A3 = std::array<int, 3>;
struct M : A4, A3 {};

// rules: STN-191
// expect: not-stone: calls std::find with a range from one std::array base of 'm' to another
bool across(const M& m) { return std::find(m.A3::begin(), m.A4::end(), 1) != m.A4::end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range from one std::array base of 'm' to another
bool across_inside(const M& m) { return std::find(m.A4::begin(), m.A3::begin() + 2, 1) != m.A4::end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range from one std::array base of 'm' to another
bool across_reversed(const M& m) { return std::find(m.A4::end(), m.A3::begin(), 1) != m.A4::end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'm' from element 3 to element 0
bool one_base_reversed(const M& m) { return std::find(m.A3::end(), m.A3::begin(), 1) != m.A3::end(); }
// rules: STN-191
// expect: stone: assuming
bool one_base(const M& m) { return std::find(m.A3::begin(), m.A3::end(), 1) != m.A3::end(); }
