// STN-20, andra stycket:
// `++`, `--`, `=` och `op=` inne i ett uttryck, när det ändrade är en lokal
// variabel eller värdeparameter av aritmetisk typ som inget i funktionen
// lånar, och namnet inte står någon annanstans i uttrycket, och uttrycket inte
// har något anrop med sidoeffekt. Då ger varje ordning samma resultat.
// Resultatet av `++i` och `i = n` (ett lvalue) får bara läsas: en referens
// till det lånar i.

#include <array>
#include <vector>

// rules: STN-21
// expect: stone
int bump(int& x) {
  x = x + 1;
  return x;
}
// rules: STN-21
// expect: stone
int take(const int& x) { return x; }
struct P {
  int n;
};

// --- godtas

// rules: STN-20
// expect: stone
int init_post(int n) {
  int i = n;
  const int old = i++;
  return old + i;
}

// rules: STN-20
// expect: stone
int init_pre(int n) {
  int i = n;
  const int k = ++i;
  return k + i;
}

// rules: STN-20
// expect: stone
int return_post(int n) {
  int i = n;
  return i++;
}

// rules: STN-20
// expect: stone
int value_param(int n) {
  const int old = n--;
  return old + n;
}

// rules: STN-20
// expect: stone: assuming
int array_fill(int x) {
  std::array<int, 4> buf{};
  int n = 0;
  buf[n++] = x;
  buf[n++] = x;
  return buf[0] + n;
}

// rules: STN-20
// expect: stone: assuming
int vector_fill(std::vector<int>& v, int x) {
  int n = 0;
  v[n++] = x;
  return n;
}

// rules: STN-20
// expect: stone: assuming
int read_index(const std::vector<int>& v) {
  int i = 0;
  int s = v[i++];
  s += v[i++];
  return s;
}

// rules: STN-20
// expect: stone
int compound(int n) {
  int s = 0;
  int i = n;
  s += i++;
  return s + i;
}

// rules: STN-20
// expect: stone
int two_locals(int n) {
  int i = n;
  int j = n;
  return i++ + j--;
}

// rules: STN-20
// expect: stone
int while_post(int n) {
  int k = 0;
  while (k++ < n) {
  }
  return k;
}

// rules: STN-20
// expect: stone
int chain(int n) {
  int a;
  int b;
  a = b = n;
  return a + b;
}

// rules: STN-20
// expect: stone
int cond_assign(int n) {
  int x;
  if ((x = n) > 0) return x;
  return 0;
}

// rules: STN-20
// expect: stone
int short_circuit(int a, int n, bool c) {
  int x = a;
  if (c && (x = n) > 0) return x + 1;
  return x;
}

// rules: STN-20
// expect: stone
double floating(double d) {
  double x = d;
  const double y = x++;
  return y + x;
}

// --- underkänns

// rules: STN-20
// expect: not-stone: side effect inside expression: ++ ('i' also occurs elsewhere in the expression)
int same_twice(int n) {
  int i = n;
  return i++ + i;
}

// rules: STN-20
// expect: not-stone: 'i' also occurs elsewhere in the expression
int same_index(std::vector<int>& v, int n) {
  int i = n;
  v[i] = i++;
  return i;
}

// rules: STN-20
// expect: not-stone: 'i' also occurs elsewhere in the expression
int self_assign(int n) {
  int i = n;
  i = i++;
  return i;
}

// rules: STN-20
// expect: not-stone: 'i' is a reference
int ref_param(std::vector<int>& v, int& i) { return v[i++]; }

// rules: STN-20
// expect: not-stone: 'i' is borrowed
int borrowed(int n) {
  int i = n;
  const int& r = i;
  return i++ + r;
}

// rules: STN-20
// expect: not-stone: 'i' is borrowed
int captured(int n) {
  int i = n;
  auto f = [&i] { return i; };
  return i++ + f();
}

// rules: STN-20
// expect: not-stone: side effect inside expression
int with_call(int n, int m) {
  int i = n;
  return bump(m) + i++;
}

// rules: STN-20
// expect: not-stone: side effect inside expression
int call_after(int n, int m) {
  int i = n;
  return i++ + bump(m);
}

// rules: STN-20
// expect: not-stone: the target is a field
int local_field(int n) {
  P p{};
  p.n = n;
  const int old = p.n++;
  return old + p.n;
}

// rules: STN-20
// expect: not-stone: 'p' is a pointer
int pointer_walk(const int* p) {
  const int a = *p++;
  return a + *p;
}

// rules: STN-20
// expect: not-stone: is used as an object, not only read
int ref_to_pre(int n) {
  int i = n;
  int& r = ++i;
  return i++ + r;
}

// rules: STN-20
// expect: not-stone: is used as an object, not only read
int arg_to_pre(int n) {
  int i = n;
  return take(++i);
}

// rules: STN-20
// expect: not-stone: is used as an object, not only read
int address_of_assign(int n) {
  int i = 0;
  const int* p = &(i = n);
  return *p;
}

// push_back gets a copy of the old value; nothing else can reach i.
// rules: STN-20
// expect: stone: assuming
int push_back_arg(std::vector<int>& v, int n) {
  int i = n;
  v.push_back(i++);
  return i;
}
