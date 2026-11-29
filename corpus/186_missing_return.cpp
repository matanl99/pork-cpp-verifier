// pork-args: --silver
//
// Slutet av en funktion med returvärde utan return (STN-114): odefinierat
// ([stmt.return]). Var Stone och Silver; hittat i en granskning
// (testsamlingen, false_stone_missing_return).

#include <cstdlib>

// rules: STN-114
// expect: not-stone: the end of the function can be reached without a return
unsigned fall_off(bool b) {
  if (b) return 1;
}

enum class Color { red, green };

// Ett värde utanför uppräknarna (static_cast<Color>(5)) går förbi alla case.
// rules: STN-114, STN-13
// expect: not-stone: the end of the function can be reached without a return
unsigned enum_switch(Color c) {
  switch (c) {
    case Color::red: return 1;
    case Color::green: return 2;
  }
}

// rules: STN-114
// expect: not-stone: the end of the function can be reached without a return
unsigned loop_without_tail(unsigned k) {
  for (unsigned i = 0; i < k; ++i)
    if (i == 3) return i;
}

// En lambdas kropp är också en funktion med returvärde.
// rules: STN-114
// expect: not-stone: the end of a lambda can be reached without a return
unsigned lambda_fall_off(bool b) {
  auto f = [](bool c) -> unsigned {
    if (c) return 1;
  };
  return f(b);
}

// Generisk lambda: instansen granskas.
// rules: STN-114
// expect: not-stone: the end of a lambda can be reached without a return
unsigned generic_lambda_fall_off(unsigned k) {
  auto f = [](auto c) -> unsigned {
    if (c != 0) return 1;
  };
  return f(k);
}

// rules: STN-114, STN-13
// expect: silver
unsigned with_default(Color c) {
  switch (c) {
    case Color::red: return 1;
    case Color::green: return 2;
    default: return 0;
  }
}

// En väg som slutar i abort når inte slutet.
// rules: STN-114, STN-113
// expect: stone: not silver: no contract for 'std::abort'
unsigned or_abort(Color c) {
  switch (c) {
    case Color::red: return 1;
    case Color::green: return 2;
  }
  std::abort();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"fall_off", [] { return static_cast<int>(fall_off(false)); }},
    {"enum_switch", [] { return static_cast<int>(enum_switch(static_cast<Color>(5))); }},
    {"loop_without_tail", [] { return static_cast<int>(loop_without_tail(2)); }},
    {"lambda_fall_off", [] { return static_cast<int>(lambda_fall_off(false)); }},
    {"generic_lambda_fall_off", [] { return static_cast<int>(generic_lambda_fall_off(0)); }},
    {"with_default", [] { return static_cast<int>(with_default(static_cast<Color>(5))); }})
#endif
