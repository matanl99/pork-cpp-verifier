// STN-99: en std-ägare i en statisk lokal konstant är alltid tom (konstant
// initiering, const), 2026-12-05. Förut blev `*e` ett krav "non-empty places
// reached through reference fields" på anroparen, som ingen anropare når, så
// in_function och caller var Stone och avrefererade en nollpekare.
#include <memory>
#include <vector>

// rules: STN-99, STN-89
// expect: not-stone: loans: dereferences 'e', which may be empty
int in_function() {
  static const std::unique_ptr<int> e;
  return *e;
}

// rules: STN-99, STN-89
// expect: not-stone: calls non-stone 'in_function'
int caller() { return in_function() + 1; }

// Med en kontroll: godtas (grenen nås aldrig).
// rules: STN-99, STN-89
// expect: stone: assuming
int guarded() {
  static const std::unique_ptr<int> e;
  if (!e) return 0;
  return *e;
}

// STN-99:s eget exempel: storleken går att fråga efter.
// rules: STN-99
// expect: stone: assuming
int none_size() {
  static const std::vector<int> none;
  return static_cast<int>(none.size());
}

// front() på en tom vektor avgör Silver (SLV-15), inte Stone.
// rules: STN-99
// expect: stone: assuming
int none_front() {
  static const std::vector<int> none;
  return none.front();
}

struct Reg {
  // rules: STN-99, STN-89
  // expect: not-stone: loans: dereferences 'e', which may be empty
  int get() const {
    static const std::unique_ptr<int> e;
    return *e;
  }
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"guarded", [] { return guarded() == 0 ? 0 : 1; }},
    {"none_size", [] { return none_size() == 0 ? 0 : 1; }})
#endif
