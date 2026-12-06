// pork-args: --silver
//
// SLV-107: parametrar från ett utvidgat parameterpaket (`T... t`) får var sitt
// namn i C, och `int()` (värdeinitiering av en skalär) är noll. Fallen
// dividerar med ett av värdena: fel parameter eller fel värde syns som en
// division med noll som saknas eller tillkommer.

// rules: SLV-107
// expect: first_div<int, int>: stone: not silver: division by zero
template <typename... T> int first_div(T... t) {
  int k[] = {t...};
  return 100 / k[0];
}
// rules: SLV-107
// expect: silver
int pack_first(int a, int b) { return a == 0 ? 0 : first_div(a, b); }
// rules: SLV-107
// expect: stone: not silver: division by zero
int pack_first_bad(int a, int b) { return b == 0 ? 0 : first_div(a, b); }

// rules: SLV-107
// expect: last_div<int, int, int>: stone: not silver: division by zero
template <typename... T> int last_div(T... t) {
  int k[] = {t...};
  return 100 / k[2];
}
// rules: SLV-107
// expect: silver
int pack_last(int a, int b, int c) { return c == 0 ? 0 : last_div(a, b, c); }
// rules: SLV-107
// expect: stone: not silver: division by zero
int pack_last_bad(int a, int b, int c) { return a == 0 ? 0 : last_div(a, b, c); }

// rules: SLV-107
// expect: silver
int scalar_init_plus_one(int x) { return x / (int() + 1); }
// rules: SLV-107
// expect: stone: not silver: division by zero
int scalar_init_zero(int x) {
  int z = int();
  return x / z;
}
// rules: SLV-107
// expect: silver
bool scalar_init_bool() { return !bool(); }
