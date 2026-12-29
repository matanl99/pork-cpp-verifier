#include <ctime>

// flow: return <- n
int minutes(int n) {
  std::tm stamp{};
  stamp.tm_min = n;
  return stamp.tm_min;
}
