// pork-args: --silver
//
// SLV-81, SLV-86: en loop vars antal varv K står i koden får gränsen
// max(--unwind, K) för sin varvräknare: range-for över en ägd array eller en
// std::array med storleken K, och `for (I i = c0; i < c1; ++i)` med
// heltalskonstanter (c1 också `a.size()` av en std::array eller
// ingen std::size), där kroppen bara läser i. Bevisaren får K + 1 varv för
// programmet. Räknaren står kvar: går loopen fler varv än K blir det ett
// fynd. Över --max-array-unwind (1024) gäller --unwind, och fyndet säger
// vad man ska höja.

#include <array>

// rules: SLV-81, SLV-86
// expect: silver: assuming type std::array
int sum70(const std::array<int, 70>& a) {
  int s = 0;
  for (const int x : a) s ^= x;
  return s;
}

// rules: SLV-81, SLV-86
// expect: silver: assuming std::array::operator[], std::array::size, type std::array
int idx70(const std::array<int, 70>& a) {
  int s = 0;
  for (unsigned i = 0; i < a.size(); ++i) s ^= a[i];
  return s;
}

// rules: SLV-81, SLV-86
// expect: silver
int carr70(const int (&a)[70]) {
  int s = 0;
  for (int i = 0; i <= 69; i++) s ^= a[i];
  return s;
}

// rules: SLV-81, SLV-86
// expect: silver
int ne72(const int (&a)[72]) {
  int s = 0;
  for (unsigned long i = 0; i != 72; ++i) s ^= a[i];
  return s;
}

// Gränsen kommer från indata: --unwind.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind)
int input_bound(unsigned n) {
  int s = 0;
  for (unsigned i = 0; i < n; ++i) s ^= 1;
  return s;
}

// Räknaren skrivs i kroppen: inget K.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind)
int changed_counter(const std::array<unsigned char, 70>& a) {
  unsigned s = 0;
  for (int i = 0; i < 70; ++i) {
    s ^= a[i];
    if (s == 7) i = 0;
  }
  return s;
}

// rules: SLV-81
// expect: silver
void rewind_at(int& i) {
  if (i == 30) i = 0;
}

// Räknaren skrivs genom en referens i ett anrop: inget K, och loopen kan gå
// för evigt.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind)
int counter_by_reference(const std::array<int, 70>& a) {
  int s = 0;
  for (int i = 0; i < 70; ++i) {
    s ^= a[i];
    rewind_at(i);
  }
  return s;
}

// Fångad med referens i en lambda: inget K.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind)
int counter_in_lambda(const std::array<int, 70>& a) {
  int s = 0;
  for (int i = 0; i < 70; ++i) {
    s ^= a[i];
    auto back = [&i] { if (i == 30) i = 0; };
    back();
  }
  return s;
}

// Över taket: --unwind, och fyndet nämner --max-array-unwind.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind or --max-array-unwind)
int over_cap(const std::array<int, 2000>& a) {
  int s = 0;
  for (const int x : a) s ^= x;
  return s;
}

// Ett körtidsfel i en sådan loop hittas fortfarande.
// rules: SLV-81
// expect: stone: not silver: arithmetic overflow
int overflow70(const std::array<int, 70>& a) {
  int s = 0;
  for (const int x : a) s += x;
  return s;
}

// A constant bound that is one conjunct of the condition is an upper bound
// on the count: the loop may stop earlier, never later.
// rules: SLV-81
// expect: silver
int stop_early(unsigned stop) {
  int n = 0;
  for (unsigned i = 0; i < 70 && i < stop; ++i) n = static_cast<int>(i) + 1;
  return n;
}

// The bound counts as many rounds as can run: a value reached only after the
// last round is still checked.
// rules: SLV-81
// expect: stone: not silver: division by zero
int stop_early_last(unsigned stop) {
  int n = 0;
  for (unsigned i = 0; i < 70 && i < stop; ++i) n = static_cast<int>(i) + 1;
  return 100 / (n - 70);
}

// With || the constant does not bound the loop.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind)
int or_bound(unsigned stop) {
  int n = 0;
  for (unsigned i = 0; i < 70 || i < stop; ++i) n = 1;
  return n;
}

// Above --max-array-unwind the finding says what to raise.
// rules: SLV-81
// expect: stone: not silver: loop proof reached the unrolling limit of 64 steps (raise --unwind or --max-array-unwind)
int stop_early_over_cap(unsigned stop) {
  int n = 0;
  for (unsigned i = 0; i < 2000 && i < stop; ++i) n = 1;
  return n;
}
