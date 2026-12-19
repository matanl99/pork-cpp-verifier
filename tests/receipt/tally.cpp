// The library: add, drain and send_first are Stone, remember is not.
#include "tally.hpp"

namespace tally {

int add(int a, int b) { return a / 2 + b / 2; }

int drain(std::vector<int>& v, const int& keep) {
  v.clear();
  return keep;
}

int send_first(Sink& s, const std::vector<int>& v) {
  if (v.empty()) return 0;
  int first = v[0];
  s.put(first);
  return first;
}

static const int* kept = nullptr;
int remember(const int& x) {
  kept = &x;
  return x;
}

}  // namespace tally
