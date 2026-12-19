#include "clear.hpp"

#include <vector>

// A separate integer: Stone with the library's receipt.
int separate() {
  std::vector<int> v{1, 2, 3};
  int keep = 7;
  return clear::clear_and_read(v, keep);
}

// keep is an element of v, which the call clears: rejected.
int overlapping() {
  std::vector<int> v{1, 2, 3};
  return clear::clear_and_read(v, v[0]);
}

int main() { return separate() + overlapping() > 0 ? 0 : 1; }
