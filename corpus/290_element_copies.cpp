// STN-148: i en std::pair/std::tuple bygger argument i element i; ett tal
// till ett element av std-typ är en kopia, också när ett annat element är en
// egen typ. En allokator (tom std-klass) till en std-konstruktor är en kopia.
#include <span>
#include <tuple>
#include <utility>
#include <vector>

struct Peek {
  std::span<const int> v;
};

struct Keep {
  std::span<const int> s;
  // rules: STN-148
  // expect: stone: assuming
  explicit Keep(const int& x) : s(&x, 1) {}
};

// rules: STN-148
// expect: stone: assuming
int pair_with_number(const std::vector<int>& s) {
  std::pair<Peek, int> a{Peek{}, 1};
  a.first.v = s;
  return a.first.v.empty() ? 0 : a.first.v[0];
}

// rules: STN-148
// expect: stone: assuming
int vector_of_peek(const std::vector<int>& s) {
  std::vector<Peek> ps(1);
  ps[0].v = s;
  return ps[0].v.empty() ? 0 : ps[0].v[0];
}

// Talet bygger Keep, som sparar en vy över det.
// rules: STN-148
// expect: not-stone: loans: 'a' borrows a temporary that is destroyed at the end of the full-expression: '5'
int keep_in_pair() {
  std::pair<Keep, int> a{5, 1};
  return a.first.s[0];
}

// rules: STN-148
// expect: not-stone: loans: 'a' borrows a temporary that is destroyed at the end of the full-expression: '5'
int keep_in_tuple() {
  std::tuple<int, Keep> a{1, 5};
  return std::get<1>(a).s[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"pair_with_number", [] { return pair_with_number({7}) == 7 ? 0 : 1; }},
               {"vector_of_peek", [] { return vector_of_peek({7}) == 7 ? 0 : 1; }})
#endif
