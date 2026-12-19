// pork-args: --silver --vector-bound=8
//
// SLV-124: a loop over a container stops at N + G + 1 rounds (17 here), so a
// loop that erases as it goes is proved within the time limit. The bound is
// 8: with 16 every proof takes most of the 10 s, and under load they run out.

// std-trust: builtin
#include <cstddef>
#include <deque>
#include <list>
#include <vector>

// rules: SLV-124
// expect: silver: assuming
std::size_t drop_negative(std::vector<int>& v) {
  for (auto it = v.begin(); it != v.end();) {
    if (*it < 0)
      it = v.erase(it);
    else
      ++it;
  }
  return v.size();
}

// rules: SLV-124
// expect: silver: assuming
std::size_t drop_negative_deque(std::deque<int>& d) {
  for (auto it = d.begin(); it != d.end();) {
    if (*it < 0)
      it = d.erase(it);
    else
      ++it;
  }
  return d.size();
}

// rules: SLV-124
// expect: silver: assuming
std::size_t drop_negative_list(std::list<int>& l) {
  for (auto it = l.begin(); it != l.end();) {
    if (*it < 0)
      it = l.erase(it);
    else
      ++it;
  }
  return l.size();
}
