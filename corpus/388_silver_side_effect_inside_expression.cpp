// pork-args: --silver --vector-bound=4
//
// STN-20, andra stycket, i Silver: en sidoeffekt inne i ett uttryck räknas ut
// en gång (index i std::vector till en temporär), och översättningen vägrar
// om den skulle skriva den två gånger (markören /*pork_seN*/). Eftervillkoren
// visar värdena: i ökar en gång per i++, och i en gren av ?: bara om grenen
// körs.

#include <array>
#include <vector>
#include <pork/annotations.hpp>

// rules: STN-20
// expect: silver: assuming
int array_fill(int x) {
  PORK_PRE(x >= -100 && x <= 100);
  PORK_POST(int r, r == 2 * x + 2);
  std::array<int, 4> buf{}; int n = 0; buf[n++] = x; buf[n++] = x; return buf[0] + buf[1] + n;
}

// rules: STN-20
// expect: silver: assuming
int vector_fill(std::vector<int>& v, int x) {
  PORK_PRE(v.size() >= 2);
  PORK_POST(int r, r == 2);
  int n = 0; v[n++] = x; v[n++] = x; return n;
}

// rules: STN-20
// expect: silver: assuming
int read_index(const std::vector<int>& v) {
  PORK_PRE(v.size() >= 2 && v[0] == 3 && v[1] == 4);
  PORK_POST(int r, r == 3 * 10 + 4 + 2);
  int i = 0; int s = v[i++] * 10; s += v[i++]; return s + i;
}

// rules: STN-20
// expect: silver
int post_pre(int n) {
  PORK_PRE(n >= 0 && n <= 100);
  PORK_POST(int r, r == 2 * n + 4);
  int i = n; const int a = i++; const int b = ++i; return a + b + i - n;
}

// rules: STN-20
// expect: silver
int chain(int n) {
  PORK_PRE(n >= 0 && n <= 100);
  PORK_POST(int r, r == 2 * n);
  int a; int b; a = b = n; return a + b;
}

// rules: STN-20
// expect: silver
int while_post(int n) {
  PORK_PRE(n >= 0 && n <= 10);
  PORK_POST(int r, r == n + 1);
  int k = 0; while (k++ < n) {} return k;
}

// rules: STN-20
// expect: silver
int cond_inc(int n, bool c) {
  PORK_PRE(n >= 0 && n <= 100);
  PORK_POST(int r, r == (c ? n + 1 : n));
  int i = n; const int z = c ? i++ : 0; return i + z - z;
}

// Ett fel eftervillkor underkänns (kontroll av fallen ovan).
// rules: STN-20
// expect: stone: not silver: postcondition of 'wrong_post'
int wrong_post(int n) {
  PORK_PRE(n >= 0 && n <= 100);
  PORK_POST(int r, r == n + 2);
  int i = n; const int a = i++; return a + 1;
}
