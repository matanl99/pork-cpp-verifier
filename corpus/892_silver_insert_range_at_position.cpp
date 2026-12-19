// pork-args: --silver
// std-trust: builtin
//
// SLV-183: insert_range(pos, rg) inserts rg's elements before pos and gives
// the position of the first of them; pos is a position of the container.

#include <array>
#include <deque>
#include <list>
#include <vector>

// rules: SLV-183
// expect: silver: assuming
int vector_middle() {
  std::vector<int> v{1, 4};
  std::array<int, 2> a{2, 3};
  auto it = v.insert_range(v.begin() + 1, a);
  return 10 / (v[1] - 2 + (*it == 2 ? 1 : 0)) + v[3];
}

// rules: SLV-183
// expect: silver: assuming
int deque_front(const std::vector<int>& src) {
  std::deque<int> d{7};
  d.insert_range(d.begin(), src);
  return d.back();
}

// rules: SLV-183, SLV-6
// expect: stone: not silver: division by zero
int list_end_counted() {
  std::list<int> l{1};
  std::vector<int> src{2, 3};
  l.insert_range(l.end(), src);
  return 10 / (static_cast<int>(l.size()) - 3);
}

// rules: SLV-183
// expect: stone: not silver: precondition of 'std::vector::iterator::operator+'
int past_the_end() {
  std::vector<int> v{1};
  std::vector<int> w{2};
  v.insert_range(v.begin() + 2, w);
  return 0;
}
