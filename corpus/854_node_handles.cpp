// std-trust: builtin
//
// A node handle owns the element extract took out of its container.

#include <map>
#include <set>
#include <unordered_map>
#include <utility>

// rules: STN-241
// expect: stone: assuming
int move_between_maps() {
  std::map<int, int> a{{1, 10}, {2, 20}};
  std::map<int, int> b;
  auto n = a.extract(1);
  n.key() = 5;
  b.insert(std::move(n));
  return b.at(5) + static_cast<int>(a.size());
}

// rules: STN-241
// expect: stone: assuming
bool extract_at_position() {
  std::set<int> s{1, 2};
  std::unordered_map<int, int> u{{1, 2}};
  auto n = s.extract(s.begin());
  auto m = u.extract(1);
  return !n.empty() && n.value() == 1 && m && m.mapped() == 2;
}

// rules: STN-241
// expect: not-stone: 'm' is used after std::move(n)
int reference_into_moved_node() {
  std::map<int, int> a{{1, 10}};
  std::map<int, int> b;
  auto n = a.extract(1);
  int& m = n.mapped();
  b.insert(std::move(n));
  return m;
}

// rules: STN-74, STN-241
// expect: not-stone: loans: the iterator argument of 'std::set<int>::extract' must point into 's'
int position_in_another_set() {
  std::set<int> s{1};
  std::set<int> t{2};
  auto n = s.extract(t.begin());
  return n.value();
}

// rules: STN-241
// expect: not-stone: loans: changes 's' while 'it' borrows 's[*]'
int iterator_kept_over_extract() {
  std::set<int> s{1, 2};
  auto it = s.begin();
  auto n = s.extract(it);
  return *it;
}

// rules: STN-241
// expect: not-stone: local reference 'r' may dangle
int reference_into_temporary_node() {
  std::unordered_map<int, int> u{{1, 2}};
  int& r = u.extract(1).mapped();
  return r;
}
