#include <pork/annotations.hpp>

struct Counter {
  int n = 0;
  Counter& bump() {
    PORK_PRE(n < 1000);
    PORK_POST(Counter& r, &r == this && n == PORK_OLD(n) + 1);
    ++n;
    return *this;
  }
  Counter& readonly() { PORK_POST(const Counter& r, this == &r && r.n == PORK_OLD(n)); return *this; }
  Counter& wrong_identity() { PORK_POST(Counter& r, &r != this); return *this; }
  Counter& wrong_type() { PORK_POST(int& r, r == 1); return *this; }
  Counter& by_value() { PORK_POST(Counter r, r.n == n); return *this; }
  Counter& wrong_return(Counter& other) { PORK_POST(Counter& r, &r == this); return other; }
};
