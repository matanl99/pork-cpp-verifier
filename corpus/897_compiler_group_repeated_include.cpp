// STN-131: a group under a condition on the compiler whose branches only
// include headers that the file includes again right after it gives the same
// text in every branch, when the headers have include guards: the second
// include is a no-op where the group included the header, and the only one
// where it did not.
// std-trust: builtin

#ifndef _MSC_VER
#include <string>  // also in the build with another compiler
#endif
// the same header again
#include <string>

// rules: STN-131
// expect: stone: assuming std::basic_string::empty, type std::allocator, type std::basic_string, type std::char_traits
bool empty_text(const std::string& s) { return s.empty(); }

// Something between the group and the repeated include: the group decides
// where the header comes in.
#ifdef __GNUC__
#include <vector>
#endif
constexpr int kSpare = 2;
#include <vector>

// rules: STN-131
// expect: not-stone: uses 'std::vector<int>::size', declared under a condition on __GNUC__
int spare_room(const std::vector<int>& v) { return static_cast<int>(v.size()) + kSpare; }

// Branches that include different headers choose code.
#if defined(__clang__)
#include <array>
#else
#include <span>
#endif
#include <array>

// rules: STN-131
// expect: not-stone: uses 'std::array<int, 3>::operator[]', declared under a condition on __clang__
int first_of(const std::array<int, 3>& a) { return a[0]; }
