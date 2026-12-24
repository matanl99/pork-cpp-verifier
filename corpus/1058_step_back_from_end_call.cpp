// STN-191: std::end(a) is one past the end. Stepping back from it with
// std::prev, or std::next with a negative count, by a constant that lands
// on an element is the same step as `std::end(a) - k`: the result is a
// position, also as the end of a forward range. A count of 0, one past the
// end or a run-time count keeps the end position rejected. The function
// objects std::ranges::prev and std::ranges::next take the same steps.

#include <algorithm>
#include <iterator>

// rules: STN-191
// expect: stone: assuming
bool in_middle(const int (&a)[4]) {
  return std::find(std::next(std::begin(a)), std::prev(std::end(a)), 1) != std::end(a);
}
// rules: STN-191
// expect: stone: assuming
bool from_start(const int (&a)[4]) { return std::find(std::prev(std::end(a), 4), std::end(a), 1) != std::end(a); }
// rules: STN-191
// expect: stone: assuming
bool next_back(const int (&a)[4]) { return std::find(std::begin(a), std::next(std::end(a), -2), 1) != std::end(a); }
// rules: STN-191
// expect: stone: assuming
long count_head(const int (&a)[4]) { return std::count(std::begin(a), std::prev(std::end(a)), 0); }
// rules: STN-191
// expect: stone: assuming
bool ranges_prev(const int (&a)[4]) {
  return std::find(std::begin(a), std::ranges::prev(std::end(a)), 1) != std::end(a);
}
// rules: STN-191
// expect: stone: assuming
bool ranges_next_back(const int (&a)[4]) {
  return std::find(std::begin(a), std::ranges::next(std::end(a), -2), 1) != std::end(a);
}

// rules: STN-191
// expect: not-stone: calls std::find with a range of 'a' from element 3 to element 1
bool reversed(const int (&a)[4]) {
  return std::find(std::prev(std::end(a)), std::next(std::begin(a)), 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: the end position 'std::end(a)' may be one past the end
bool by_zero(const int (&a)[4]) { return std::find(std::begin(a), std::prev(std::end(a), 0), 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: the end position 'std::end(a)' may be one past the end
bool too_far(const int (&a)[4]) { return std::find(std::prev(std::end(a), 5), std::end(a), 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: the end position 'std::end(a)' may be one past the end
bool past_end(const int (&a)[4]) { return std::find(std::begin(a), std::next(std::end(a)), 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: the end position 'std::end(a)' may be one past the end
bool run_time(const int (&a)[4], int k) { return std::find(std::begin(a), std::prev(std::end(a), k), 1) != std::end(a); }
// rules: STN-191
// expect: not-stone: the end position 'std::end(a)' may be one past the end
bool ranges_too_far(const int (&a)[4]) {
  return std::find(std::ranges::prev(std::end(a), 5), std::end(a), 1) != std::end(a);
}
// rules: STN-191
// expect: not-stone: the end position 'std::end(a)' may be one past the end
bool ranges_past_end(const int (&a)[4]) {
  return std::find(std::begin(a), std::ranges::next(std::end(a)), 1) != std::end(a);
}
