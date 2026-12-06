// STN-21, STN-54: regeln om ett enda anrop med sidoeffekt gäller också
// - ett anrop som når en port genom ett argument, fast funktionen är const
//   och tar const& (`query(holder)` där Holder har en referens till porten):
//   det räknas som anropet med sidoeffekt;
// - hela villkoret i en while, som i en if: det utvärderas helt före varje
//   varv.
// Och en lokal skalär som returneras (`return k;`, ett xvalue i C++23) är
// fortfarande bara läst: den får stå bredvid anropet.

#include <vector>

struct Port {
  virtual int read() const = 0;
  virtual void poke() const = 0;
};
struct Holder {
  const Port& port;
};
struct Box {
  int x;
};

// rules: STN-54
// expect: stone: assuming
int query(const Holder& h) { return h.port.read(); }
// rules: STN-54
// expect: stone: assuming
int peek(const Holder& h, const Box& b) {
  h.port.poke();
  return b.x;
}
// rules: STN-21
// expect: stone
int read(int n) { return n; }
// rules: STN-21
// expect: stone
int bump(int& n) {
  n = n + 1;
  return n;
}
// rules: STN-21
// expect: stone: assuming
int grow(std::vector<int>& v) {
  v.push_back(1);
  return 1;
}
// rules: STN-21
// expect: stone
int take(const int& x) { return x; }

// --- godtas ---

// rules: STN-21, STN-54
// expect: stone: assuming
int nested_indirect(const Holder& holder) { return read(query(holder)); }

// rules: STN-21, STN-54
// expect: stone: assuming
int indirect_plus(const Holder& holder) { return query(holder) + 1; }

// rules: STN-21
// expect: stone
int while_whole(int n) {
  int k = 0;
  while (bump(n)) {
    k = k + 1;
    if (k > 3) break;
  }
  return n + k;
}

// rules: STN-21
// expect: stone
int while_compare(int n) {
  int k = 0;
  while (bump(n) > k) k = k + 2;
  return k;
}

// rules: STN-21, STN-54
// expect: stone: assuming
int while_port(const Holder& h) {
  int k = 0;
  while (query(h) > k) k = k + 1;
  return k;
}

// rules: STN-21
// expect: stone
int returned_local(int n) {
  int k = 0;
  if (bump(n) > k) return 1;
  return k;
}

// --- underkänns ---

// rules: STN-21, STN-54
// expect: not-stone: two calls with side effects in one expression: 'query' and 'query'
int two_indirect(const Holder& h) { return query(h) + query(h); }

// rules: STN-21, STN-54
// expect: not-stone: two calls with side effects in one expression: 'query' and 'bump'
int indirect_and_bump(const Holder& h, int n) { return query(h) + bump(n); }

// rules: STN-21, STN-54
// expect: not-stone: the expression also reads 'b.x', which 'peek' may change
int indirect_reads_field(const Holder& h, const Box& b) { return peek(h, b) + b.x; }

// rules: STN-21
// expect: not-stone: two calls with side effects in one expression: 'bump' and 'bump'
int while_two(int n) {
  while (bump(n) + bump(n) < 10) n = n + 1;
  return n;
}

// rules: STN-21
// expect: not-stone: the expression also reads 'n', which 'bump' may change
int while_reads_argument(int n) {
  while (bump(n) < n) n = n + 1;
  return n;
}

// Villkoret ändrar v medan r lånar ett element: lånemodellen.
// rules: STN-21
// expect: not-stone: loans: changes 'v' while 'r' borrows
int while_loan(std::vector<int> v) {
  const int& r = v[0];
  int s = 0;
  while (grow(v)) {
    s = s + r;
    if (s > 3) break;
  }
  return s;
}

// k lånas av en referens, ett const&-argument eller en fångst: inte bara läst.
// rules: STN-21
// expect: not-stone: the expression also reads 'k', which 'bump' may change
int returned_borrowed(int n) {
  int k = 0;
  const int& r = k;
  if (bump(n) > k) return r;
  return k;
}
// rules: STN-21
// expect: not-stone: the expression also reads 'k', which 'bump' may change
int returned_argument(int n) {
  int k = 0;
  int s = take(k);
  if (bump(n) > k) return s;
  return k;
}
// rules: STN-21
// expect: not-stone: the expression also reads 'k', which 'bump' may change
int returned_captured(int n) {
  int k = 0;
  auto f = [&k] { return k; };
  if (bump(n) > k) return f();
  return k;
}
