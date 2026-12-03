// SLV-62: en consteval-funktion körs bara av kompilatorn, och UB under
// konstantevaluering är ett kompileringsfel ([expr.const]). Den får ingen
// Silver-dom; Stone-domen står kvar. Ett anrop av den är en konstant (STN-80),
// så anroparen bevisas som vanligt.
// pork-args: --silver
#include <climits>

// rules: SLV-62, STN-80
// expect: stone
consteval int add(int a, int b) { return a + b; }

// rules: SLV-62
// expect: stone
consteval int divide(int a, int b) { return a / b; }

// rules: SLV-62, STN-80
// expect: silver
int uses_constant(int a) { return a / 2 + add(INT_MAX - 5, 5) * 0; }

// En constexpr-funktion kan köras vid körning: den bevisas.
// rules: SLV-62
// expect: stone: not silver: arithmetic overflow
constexpr int add_runtime(int a, int b) { return a + b; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"uses_constant", [] { return uses_constant(4) == 2 ? 0 : 1; }},
    {"add_runtime", [] { return add_runtime(INT_MAX, 1) == 0 ? 0 : 1; }})
#endif
