// STN-89, STN-112: std::ranges::next and std::ranges::prev are function
// objects; a step with them is the same step as std::next/std::prev, so
// the pointer it gives may be null like theirs (a call on the object is not
// a member of a container that answers for its own pointer).

#include <iterator>

// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int std_prev(const int* p) { return *std::prev(p); }
// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int ranges_prev(const int* p) { return *std::ranges::prev(p); }
// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int ranges_next_by_two(const int* p) { return *std::ranges::next(p, 2); }
// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int ranges_next(const int* p) { return *std::ranges::next(p); }
// rules: STN-89, STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int past_the_end(const int (&a)[4]) { return *std::ranges::next(std::begin(a), 4); }
