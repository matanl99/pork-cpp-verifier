// A program that links the library and sees only its header.
#include "tally.hpp"

#include <vector>

int sum_pair(int a, int b) { return tally::add(a, b); }

int drain_other() {
  std::vector<int> v{1, 2};
  int k = 3;
  return tally::drain(v, k);
}

int drain_own_element() {
  std::vector<int> v{1, 2};
  return tally::drain(v, v[0]);
}

int keep_it(int y) { return tally::remember(y); }

struct Count : tally::Sink {
  int n = 0;
  void put(int) override { ++n; }
};
int send_counted() {
  Count c;
  std::vector<int> v{4};
  return tally::send_first(c, v);
}

// STN-188: composition roots whose constructors are in the library.
void feed_root() {
  Count c;
  tally::Feeder f(c);
  f.feed(1);
}
void start_root() {
  Count c;
  tally::Starter s(c);
  s.feed(1);
}

// The flow of split from the receipt: it overwrites hi and lo, so their
// initialisations have no effect (a warning, BRZ-7).
int split_sum(int x) {
  int hi = 0;
  int lo = 0;
  tally::split(x, hi, lo);
  return hi + lo;
}

// The loan summaries from the receipt: the box borrows v itself, so clearing
// v while the box lives is safe; read_at requires a pointer that is not null.
int box_then_clear() {
  std::vector<int> v{1, 2};
  tally::Box b(v);
  v.clear();
  return b.first();
}

int read_null() { return tally::read_at(nullptr); }

// Calls a library function that uses std inside only (std::array).
int use_alternating() { return tally::alternating(); }
int sum_to_ten() { return tally::sum_to(10); }

// STN-234: what a program gives tally::apply shall be Stone and not throw,
// also when the throw is in the library (its receipt assumes it).
int use_halve(int x) { return tally::apply(tally::halve, x); }
int use_checked(int x) { return tally::apply(tally::checked, x); }
int via_checked(int x) { return tally::checked(x) + 1; }
int use_via_checked(int x) { return tally::apply(via_checked, x); }

// A function of the library that reads a local std::istringstream.
int parse_first(const std::string& s) { return tally::first_number(s); }
