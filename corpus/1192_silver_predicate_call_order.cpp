// pork-args: --silver --no-warnings --silver-timeout=30
//
// SLV-48: find_if, find_if_not, all_of, any_of and none_of promise the
// result and "at most last - first" applications ([alg.find],
// [alg.all.of], [alg.any.of], [alg.none.of]), not which elements are tested
// nor in what order. A predicate whose calls share state (a capture by
// reference) can see the order: a claim about it is not proved. A
// predicate without state gives each element one answer, so its result is
// proved as before.

#include <algorithm>
#include <array>
#include <cassert>
#include <vector>

// The first element tested need not be *first.
// rules: SLV-48
// expect: stone: not silver: assertion 'first == 1'
int first_tested() {
  std::vector<int> c{1, 2, 3, 4};
  int first = -1;
  auto it = std::find_if(c.begin(), c.end(), [&first](int x) {
    if (first < 0) first = x;
    return x == 3;
  });
  assert(first == 1);
  return it == c.end() ? 0 : first;
}

// Nor need the calls before the hit go in order.
// rules: SLV-48
// expect: stone: not silver: assertion 'rising'
bool calls_in_order() {
  std::vector<int> c{1, 2, 3, 4};
  int last = 0;
  bool rising = true;
  bool any = std::any_of(c.begin(), c.end(), [&last, &rising](int x) {
    if (x < last) rising = false;
    last = x;
    return x == 4;
  });
  assert(rising);
  return any;
}

// A running index compared with the element assumes the order.
// rules: SLV-48
// expect: stone: not silver: assertion 'in_place'
bool index_matches() {
  std::array<int, 3> a{0, 1, 2};
  int k = 0;
  bool in_place = true;
  bool all = std::all_of(a.begin(), a.end(), [&k, &in_place](int x) {
    if (x != k) in_place = false;
    k = k + 1;
    return x >= 0;
  });
  assert(in_place);
  return all;
}

// The result holds for every order: it is the first element where the
// predicate holds, and every element before it was tested.
// rules: SLV-48
// expect: silver: assuming
int result_with_state() {
  std::vector<int> c{5, 7, 9, 7};
  int calls = 0;
  auto it = std::find_if(c.begin(), c.end(), [&calls](int x) {
    calls = calls + 1;
    return x == 7;
  });
  assert(it == c.begin() + 1);
  assert(calls >= 2 && calls <= 4);
  return *it;
}

// rules: SLV-48
// expect: silver: assuming
bool none_with_state() {
  std::vector<int> a{1, 2, 3};
  int seen = 0;
  bool none = std::none_of(a.begin(), a.end(), [&seen](int x) {
    seen = seen + 1;
    return x > 5;
  });
  assert(none && seen == 3);
  return none;
}

// A capture by copy of a value: no state, the result as before.
// rules: SLV-48
// expect: silver: assuming
int by_copy(int k) {
  std::vector<int> c{1, 2, 3, 4};
  auto it = std::find_if(c.begin(), c.end(), [k](int x) { return x == k; });
  assert(k < 1 || k > 4 || *it == k);
  return it == c.end() ? 0 : *it;
}
