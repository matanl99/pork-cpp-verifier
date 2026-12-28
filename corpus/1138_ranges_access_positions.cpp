// std::ranges::begin, end, cbegin and cend of an array are positions in it
// ([range.access]), as std::begin and std::end are: a constant step that
// stays inside the array may be read (STN-191).
// std-trust: builtin
#include <array>
#include <iterator>
#include <ranges>

// rules: STN-191
// expect: stone: assuming
int last_of_c_array(const int (&a)[4]) { return *(std::ranges::end(a) - 1); }

// rules: STN-191
// expect: stone: assuming
int last_of_c_array_const(const int (&a)[4]) { return *(std::ranges::cend(a) - 1); }

// rules: STN-191
// expect: stone: assuming
int third_of_c_array(const int (&a)[4]) { return *(std::ranges::begin(a) + 2); }

// rules: STN-191
// expect: stone: assuming
int last_of_std_array(const std::array<int, 4>& a) { return *(std::ranges::end(a) - 1); }

// rules: STN-191
// expect: stone: assuming
int last_of_std_array_const(const std::array<int, 4>& a) { return *(std::ranges::cend(a) - 1); }

// --- Still rejected ---

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: -
int before_c_array(const int (&a)[4]) { return *(std::ranges::end(a) - 5); }

// rules: STN-191
// expect: not-stone: pointer arithmetic or ordering: +
int past_c_array(const int (&a)[4]) { return *(std::ranges::begin(a) + 4); }

// rules: STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null
int end_of_c_array(const int (&a)[4]) { return *std::ranges::end(a); }

// rules: STN-191
// expect: not-stone: steps a std::array iterator to position 5 of an array of 4
int past_std_array(const std::array<int, 4>& a) { return *(std::ranges::cend(a) + 1); }
