// pork-args: --silver --no-warnings --silver-timeout=30
//
// SLV-48: find_if, find_if_not, all_of, any_of and none_of apply their
// predicate "at most last - first" times ([alg.find], [alg.all.of],
// [alg.any.of], [alg.none.of]). An implementation may stop at the first
// element that decides the answer, or go on: Silver leaves the calls after
// it open, so a count of the calls is proved only up to last - first.
// count_if applies it exactly last - first times ([alg.count]).

#include <algorithm>
#include <array>
#include <cassert>
#include <vector>

// rules: SLV-48
// expect: silver: assuming
bool find_if_calls_at_most(void) {
  std::vector<int> c{1, 2, 2, 3};
  int calls = 0;
  const auto it = std::find_if(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(it == c.begin() + 1);
  assert(2 <= calls && calls <= 4);
  return true;
}

// The libstdc++ count, which the standard does not promise.
// rules: SLV-48
// expect: stone: not silver: assertion
bool find_if_calls_exact(void) {
  std::vector<int> c{1, 2, 2, 3};
  int calls = 0;
  const auto it = std::find_if(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(it != c.end());
  assert(calls == 2);
  return true;
}

// rules: SLV-48
// expect: stone: not silver: assertion
bool ranges_find_if_not_calls_exact(void) {
  std::vector<int> c{2, 2, 3, 2};
  int calls = 0;
  const auto it = std::ranges::find_if_not(c, [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(it != c.end());
  assert(calls == 3);
  return true;
}

// rules: SLV-48
// expect: silver: assuming
bool any_of_calls_at_most(void) {
  std::vector<int> c{1, 2, 3};
  int calls = 0;
  const bool r = std::any_of(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(r);
  assert(calls >= 2 && calls <= 3);
  return true;
}

// rules: SLV-48
// expect: stone: not silver: assertion
bool all_of_calls_exact(void) {
  std::vector<int> c{2, 1, 2};
  int calls = 0;
  const bool r = std::all_of(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(!r);
  assert(calls == 2);
  return true;
}

// rules: SLV-48
// expect: stone: not silver: assertion
bool none_of_calls_exact(void) {
  std::vector<int> c{1, 2, 3};
  int calls = 0;
  const bool r = std::ranges::none_of(c, [&calls](int e) {
    ++calls;
    return e == 1;
  });
  assert(!r);
  assert(calls == 1);
  return true;
}

// No hit: every element is applied, and no further call is left.
// rules: SLV-48
// expect: silver: assuming
bool find_if_no_hit_calls_all(void) {
  std::vector<int> c{1, 3, 5};
  int calls = 0;
  const auto it = std::find_if(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(it == c.end());
  assert(calls == 3);
  return true;
}

// A further call may be on any element: the predicate must be safe on
// those after the hit too.
// rules: SLV-48
// expect: stone: not silver: division by zero
bool find_if_later_element_divides(void) {
  std::vector<int> c{5, 0};
  const auto it = std::find_if(c.begin(), c.end(), [](int e) { return 10 / e == 2; });
  assert(it == c.begin());
  return true;
}

// count_if is exact.
// rules: SLV-48
// expect: silver: assuming
bool count_if_calls_exact(void) {
  std::vector<int> c{1, 2, 2, 3};
  int calls = 0;
  const auto n = std::count_if(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(n == 2);
  assert(calls == 4);
  return true;
}

// std::find has no predicate to call.
// rules: SLV-48
// expect: silver: assuming
bool find_value(void) {
  std::vector<int> c{1, 2, 2, 3};
  const auto it = std::find(c.begin(), c.end(), 2);
  assert(it == c.begin() + 1);
  return true;
}

// Positions in a std::array (STN-191) take the same model.
// rules: SLV-48, STN-191
// expect: stone: not silver: assertion
bool array_any_of_calls_exact(void) {
  std::array<int, 3> c{1, 2, 3};
  int calls = 0;
  const bool r = std::any_of(c.begin(), c.end(), [&calls](int e) {
    ++calls;
    return e == 2;
  });
  assert(r);
  assert(calls == 2);
  return true;
}
