// pork-args: --silver
// En std-mall vars pack håller värden, inte typer (std::integer_sequence):
// SLV-76 gick igenom packet och pork avbröts (clang-assertion i
// getAsType). Hittat i magic_enum 2026-12-04.
#include <utility>

struct S {
  std::integer_sequence<int, 1, 2, 3> seq;
  int v;
  // rules: SLV-76
  // expect: stone: not silver: cannot translate to C: type std::integer_sequence<int, 1, 2, 3> (trusted type) is not supported yet
  S() : seq{}, v(1) {}
};
// rules: SLV-76
// expect: stone: not silver: cannot translate to C: type std::integer_sequence<int, 1, 2, 3> (trusted type) is not supported yet
int f() {
  S s;
  return s.v;
}
