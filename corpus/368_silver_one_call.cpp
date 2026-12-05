// pork-args: --silver
//
// P-40 (STN-21): C ordnar inte heller delarna i ett uttryck, men med ett
// anrop med sidoeffekt och inget annat som det når spelar ordningen ingen
// roll. Domen är densamma som för den omskrivna formen med en egen sats.

#include <pork/annotations.hpp>

// rules: STN-21
// expect: silver
int bump(int& n) {
  PORK_PRE(n < 1000 && n > -1000);
  n = n + 1;
  return n;
}

// rules: STN-21
// expect: silver
int times_inline(int start) {
  PORK_PRE(start < 100 && start > -100);
  int n = start;
  return bump(n) * 2;
}

// rules: STN-21
// expect: silver
int times_split(int start) {
  PORK_PRE(start < 100 && start > -100);
  int n = start;
  const int r = bump(n);
  return r * 2;
}

// Förvillkoret för bump gäller också inne i uttrycket.
// rules: STN-21
// expect: stone: not silver: precondition
int times_unchecked(int start) {
  int n = start;
  return bump(n) * 2;
}

struct IScale {
  virtual int scale(int x) = 0;
  virtual ~IScale() = default;
};

// Porten har inget kontrakt, och + 1 kan svämma över, som i den omskrivna
// formen. Vilket skäl som rapporteras beror på bevisaren.
// rules: STN-21, STN-54
// expect: stone: not silver:
int port_inline(IScale& s, int x) {
  return s.scale(x) + 1;
}
