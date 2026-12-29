#include <ctime>

// flow: return <- n
// flow: no effect: the initialisation of 'stamp' at line 6
int minutes(int n) {
  std::tm stamp{};
  stamp.tm_min = n;
  return stamp.tm_min;
}
