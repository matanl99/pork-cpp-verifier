// STN-89, STN-191: std::next or std::prev of an array position (std::begin,
// std::end, `a + k`) with constant counts that lands on an element is that
// element's address, never null, as `*(std::end(a) - 1)` is. The end itself
// and a run-time count may be null for the loan model.

#include <iterator>

// rules: STN-89, STN-191
// expect: stone: assuming
int last(const int (&a)[4]) { return *std::prev(std::end(a)); }
// rules: STN-89, STN-191
// expect: stone: assuming
int third(const int (&a)[4]) { return *std::next(std::begin(a), 2); }
// rules: STN-89, STN-191
// expect: stone: assuming
int first_from_end(const int (&a)[4]) { return *std::next(std::end(a), -4); }
// rules: STN-89, STN-191
// expect: stone: assuming
int nested(const int (&a)[4]) { return *std::next(std::prev(std::end(a), 3)); }

// rules: STN-89, STN-191, STN-39
// expect: not-stone: the end position 'std::next(std::begin(a), 4)' may be one past the end
int at_end(const int (&a)[4]) { return *std::next(std::begin(a), 4); }
// rules: STN-89, STN-191
// expect: not-stone: loans: dereferences a pointer, which may be null
int run_time(const int (&a)[4], int k) { return *std::next(std::begin(a), k); }
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int from_parameter(const int* p) { return *std::next(p); }
