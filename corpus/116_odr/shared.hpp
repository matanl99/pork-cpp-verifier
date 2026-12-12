// Funktioner definierade i en header som två översättningsenheter inkluderar
// (STN-94). Samma definition i båda: en dom per funktion. Olika definitioner
// (ett makro före #include) bryter mot ODR ([basic.def.odr]): länkaren väljer
// en av dem, så ingen får ge domen.
#pragma once

extern int counter;

// rules: STN-94
// expect: stone
inline int twice(int x) { return 2 * x; }

struct Box {
  int n;
  // rules: STN-94
  // expect: stone
  int doubled() const { return twice(n); }
};

template <typename T>
// rules: STN-94
// expect: pick<int>: stone
// expect: pick<long>: stone
T pick(T a, T b) { return a < b ? a : b; }

#ifdef USE_COUNTER
inline int base() { return counter; }
#else
// rules: STN-94
// expect: not-stone: defined differently in the translation units
inline int base() { return 1; }
#endif

// A class, a typedef or a constant defined differently in the units: a
// function with the same text over it is proved against one definition and
// runs with the other (an index within 8 elements, given 2).
struct Cells {
#ifdef USE_COUNTER
  int v[2];
#else
  int v[8];
#endif
};
// rules: STN-94
// expect: not-stone: uses 'Cells', defined differently in the translation units
inline int seventh(const Cells& c) { return c.v[7]; }

#ifdef USE_COUNTER
using Count = short;
constexpr int kWidth = 2;
#else
using Count = int;
constexpr int kWidth = 8;
#endif
// rules: STN-94
// expect: not-stone: uses 'Count', defined differently in the translation units
inline Count widen(Count c) { return c; }
// rules: STN-94
// expect: not-stone: uses 'kWidth', defined differently in the translation units
inline int clip(int i) { return i < kWidth ? i : 0; }

// The same definitions in both units: as before.
struct Same {
  int v[4];
};
// rules: STN-94
// expect: stone
inline int third(const Same& s) { return s.v[3]; }
