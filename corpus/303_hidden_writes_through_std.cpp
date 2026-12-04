// STN-165: egen kod som en std-funktion kör (STN-67) och som skriver genom en
// dold referens gör std-anropet till en sidoeffekt (granskning 2026-12-04, C2).
#include <algorithm>
#include <functional>
#include <vector>

struct Ctx {
  int hits = 0;
};
struct Counting {
  Ctx& c_;
  // rules: STN-165
  // expect: stone
  explicit Counting(Ctx& c) : c_(c) {}
  // rules: STN-165
  // expect: stone
  bool operator()(int) const {
    c_.hits = c_.hits + 1;
    return true;
  }
};
struct Reading {
  Ctx& c_;
  // rules: STN-165
  // expect: stone
  explicit Reading(Ctx& c) : c_(c) {}
  // rules: STN-165
  // expect: stone
  bool operator()(int x) const { return x < c_.hits; }
};

// rules: STN-165
// expect: not-stone: side effect inside expression: call to 'std::invoke<const Counting &, int>' may modify through reference field 'Counting::c_' of 'p'
int through_invoke(const Counting& p, const Ctx& c) { return (std::invoke(p, 1) ? 1 : 0) + c.hits; }

// rules: STN-165
// expect: not-stone: side effect inside expression: call to 'std::cref<Counting>' may modify through reference field 'Counting::c_' of 'p'
int through_count_if(const Counting& p, const Ctx& c, const std::vector<int>& v) {
  return static_cast<int>(std::count_if(v.begin(), v.end(), std::cref(p))) + c.hits;
}

// rules: STN-165
// expect: stone: assuming
int reading_through_invoke(const Reading& p, const Ctx& c) { return (std::invoke(p, 1) ? 1 : 0) + c.hits; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Counting::Counting", [] { Ctx c; Counting p(c); return p(0) ? 0 : 1; }},
    {"Counting::operator()", [] { Ctx c; Counting p(c); return p(0) && c.hits == 1 ? 0 : 1; }},
    {"Reading::Reading", [] { Ctx c; Reading p(c); return p(-1) ? 0 : 1; }},
    {"Reading::operator()", [] { Ctx c{2}; Reading p(c); return p(1) ? 0 : 1; }},
    {"reading_through_invoke", [] { Ctx c{2}; Reading p(c); return reading_through_invoke(p, c) == 3 ? 0 : 1; }})
#endif
