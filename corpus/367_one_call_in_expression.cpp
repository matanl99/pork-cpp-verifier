// P-40 (STN-21): ett enda anrop med sidoeffekt (ett T&-argument, ett
// icke-const objekt eller en port, STN-54) får stå inne i ett större
// uttryck, när resten av uttrycket bara läser sådant som anropet inte kan nå.
// C++ ordnar inte delarna i ett uttryck, men med en sidoeffekt och inget
// annat som den når ger varje ordning samma resultat. Omskrivningen med en
// egen sats godtas redan och betyder samma sak.

#include <vector>

struct IScale {
  virtual int scale(int x) = 0;
  virtual ~IScale() = default;
};

// rules: STN-21
// expect: stone
int bump(int& n) {
  n = n + 1;
  return n;
}
// rules: STN-21
// expect: stone
int twice(int v) { return 2 * v; }
// rules: STN-21
// expect: stone: assuming
int grow(std::vector<int>& v) {
  v.push_back(1);
  return 0;
}
// rules: STN-21
// expect: stone
bool consume(int& digits, int ch) {
  if (ch < 0 || ch > 9) return false;
  digits = digits * 10 + ch;
  return true;
}
constexpr int factor = 3;

// --- ett anrop med sidoeffekt, resten når det inte ---

// rules: STN-21, STN-54
// expect: stone: assuming dispatch IScale::scale
int port_plus_const(IScale& s, int x) { return s.scale(x) + 1; }

// rules: STN-21, STN-54
// expect: stone: assuming dispatch IScale::scale
int port_plus_value(IScale& s, int x, int y) { return s.scale(x) + y; }

// rules: STN-21, STN-54
// expect: stone: assuming dispatch IScale::scale
bool port_compare(IScale& s, int x) { return s.scale(x) > 0; }

// rules: STN-21, STN-54
// expect: stone: assuming dispatch IScale::scale
int port_in_pure_call(IScale& s, int x) { return twice(s.scale(x)); }

// rules: STN-21, STN-54
// expect: stone: assuming dispatch IScale::scale
int port_in_condition(IScale& s, int x) {
  if (s.scale(x) + 1 > 3) return 1;
  return 0;
}

// rules: STN-21
// expect: stone
int ref_times_two(int start) {
  int n = start;
  return bump(n) * 2;
}

// rules: STN-21
// expect: stone
int negated_condition(int ch) {
  int digits = 0;
  if (!consume(digits, ch)) return -1;
  return digits;
}

// rules: STN-21, STN-54
// expect: stone: assuming dispatch IScale::scale
int init_with_local(IScale& s, int x) {
  const int k = 3;
  const int r = s.scale(x) * k;
  return r;
}

// Två lokala: anropet nämner bara m.
// rules: STN-21
// expect: stone
int other_local(int a, int b) {
  int m = a;
  const int n = b;
  return bump(m) + n * factor;
}

// --- underkänns ---

// Två anrop med sidoeffekt: ordningen kan ändra porten.
// rules: STN-21, STN-54
// expect: not-stone: two calls with side effects in one expression: 'IScale::scale' and 'IScale::scale'
int two_port_calls(IScale& s, int x, int y) { return s.scale(x) + s.scale(y); }

// Anropet ändrar n, och n läses i samma uttryck.
// rules: STN-21
// expect: not-stone: the expression also reads 'n', which 'bump' may change
int ref_and_read(int start) {
  int n = start;
  return bump(n) + n;
}

// En referens till n: anropet ändrar n genom r.
// rules: STN-21
// expect: not-stone: the expression also reads 'n', which 'bump' may change
int alias_and_read(int start) {
  int n = start;
  int& r = n;
  return bump(r) + n;
}

// Porten kan hålla en referens till det limit refererar till.
// rules: STN-21, STN-54
// expect: not-stone: the expression also reads 'limit', which 'IScale::scale' may change
int port_and_ref_param(IScale& s, int x, const int& limit) { return s.scale(x) + limit; }

// Den yttre funktionen har också en sidoeffekt.
// rules: STN-21, STN-54
// expect: not-stone: two calls with side effects in one expression: 'bump' and 'IScale::scale'
int port_into_ref_call(IScale& s, int x, int& out) { return bump(out) + s.scale(x); }

// En metod: porten kan nå *this genom en kontextreferens.
struct Game {
  IScale& scale_;
  int score_ = 0;
  // rules: STN-21, STN-54
  // expect: not-stone: the expression also reads 'score_', which 'IScale::scale' may change
  int next(int x) { return scale_.scale(x) + score_; }
};

// v[0] lånar in i v, och grow kan omallokera v.
// rules: STN-21
// expect: not-stone: two calls with side effects in one expression: 'std::vector<int>::operator[]' and 'grow'
int loan_in_expression(std::vector<int>& v) {
  if (v.empty()) return 0;
  return v[0] + grow(v);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
struct Doubler final : IScale {
  int scale(int x) override { return 2 * x; }
};
PORK_RUN_CASES(
    {"port_plus_const", [] { Doubler d; return port_plus_const(d, 3) == 7 ? 0 : 1; }},
    {"port_plus_value", [] { Doubler d; return port_plus_value(d, 3, 4) == 10 ? 0 : 1; }},
    {"port_compare", [] { Doubler d; return port_compare(d, 3) ? 0 : 1; }},
    {"port_in_pure_call", [] { Doubler d; return port_in_pure_call(d, 3) == 12 ? 0 : 1; }},
    {"port_in_condition", [] { Doubler d; return port_in_condition(d, 3) == 1 ? 0 : 1; }},
    {"ref_times_two", [] { return ref_times_two(4) == 10 ? 0 : 1; }},
    {"negated_condition", [] { return negated_condition(7) == 7 && negated_condition(12) == -1 ? 0 : 1; }},
    {"init_with_local", [] { Doubler d; return init_with_local(d, 2) == 12 ? 0 : 1; }},
    {"other_local", [] { return other_local(1, 2) == 8 ? 0 : 1; }})
#endif
