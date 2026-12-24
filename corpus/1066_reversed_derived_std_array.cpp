// STN-191: a class derived from std::array whose begin() and end() are the
// std::array's own is that std::array: the base is the same storage, so a
// reversed range of it is rejected as one of the std::array. A class that
// declares its own end() is not followed.
// std-trust: builtin

#include <algorithm>
#include <array>
#include <iterator>

using A = std::array<int, 4>;
struct D : A {};
struct E : D {};

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'd' from element 4 to element 0
bool members(const D& d) { return std::find(d.end(), d.begin(), 1) != d.end(); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'd' from element 4 to element 0
bool free_functions(const D& d) { return std::find(std::end(d), std::begin(d), 1) != std::end(d); }
// rules: STN-191
// expect: not-stone: calls std::find with a range of 'e' from element 4 to element 0
bool two_levels(const E& e) { return std::find(e.cend(), e.cbegin(), 1) != e.cend(); }
// rules: STN-191
// expect: stone: assuming
bool forward(const D& d) { return std::find(d.begin(), d.end(), 1) != d.end(); }
