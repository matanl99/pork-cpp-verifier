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
