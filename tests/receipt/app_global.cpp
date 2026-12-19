// A program that gives the library an override of Sink::put that is not
// Stone: the library's verdict of send_first assumed every override is.
#include "tally.hpp"

#include <vector>

int total = 0;
struct Global : tally::Sink {
  void put(int x) override { total += x; }
};
int send_global() {
  Global g;
  std::vector<int> v{4};
  return tally::send_first(g, v);
}
