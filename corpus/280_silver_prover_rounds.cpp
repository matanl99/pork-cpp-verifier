// pork-args: --silver --vector-bound 4 --vector-growth=0 --unwind 4
//
// SLV-86: bevisaren rullar ut max(--unwind, N + G) + 1 varv, så porks egna
// loopar (högst N + G varv, här 4) rullas ut helt. Källkodens loopar har egna
// räknare (SLV-81) och slår till vid --unwind som förut.
#include <pork/annotations.hpp>
#include <string>
#include <string_view>

// std::string(sv) kopierar i en loop med högst N varv.
// rules: SLV-86
// expect: silver: assuming
std::size_t copy_size(std::string_view sv) { return std::string(sv).size(); }

// == på strängar jämför i en loop med högst N varv.
// rules: SLV-86
// expect: silver: assuming
bool same(const std::string& a, const std::string& b) { return a == b; }

// En egen loop med tre varv: inom --unwind (K varv kräver K + 1, som cbmc).
// rules: SLV-86, SLV-81
// expect: silver
int three() {
  int s = 0;
  for (int i = 0; i < 3; ++i) s += i;
  return s;
}

// En egen loop med fyra varv i koden (P-15): gränsen och bevisarens varv är 4
// (+ 1).
// rules: SLV-86, SLV-81
// expect: silver: assuming loop at line 35: 4 iterations
int four() {
  int s = 0;
  for (int i = 0; i < 4; ++i) s += i;
  return s;
}

// Fyra varv som inte står i koden: räknaren slår till vid --unwind som förut.
// rules: SLV-86, SLV-81
// expect: stone: not silver: loop may need more than 4 iterations (raise --unwind)
int four_open() {
  int s = 0;
  int i = 0;
  for (; i < 4; ++i) s += i;
  return s;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"copy_size", [] { return copy_size("abc") == 3 ? 0 : 1; }},
               {"same", [] { return same("ab", "ab") ? 0 : 1; }},
               {"three", [] { return three() == 3 ? 0 : 1; }},
               {"four", [] { return four() == 6 ? 0 : 1; }})
#endif
