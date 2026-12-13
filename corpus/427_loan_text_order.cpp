// Two loans that one change breaks (STN-62): the reason names one of them. It
// is the variable declared first, whatever the order of the loans: the choice
// follows the source, not addresses, so it is the same in every run. A case
// this small cannot show the old behaviour (the addresses followed the order
// of allocation, which is the source order here too); the runs over larger
// projects can.

#include <vector>

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'b' borrows 'v[*]' and is used later (changed at line 16, used at line 17)
int first_declared_is_named(std::vector<int>& v) {
  if (v.size() < 2) return 0;
  int& b = v[1];
  int& a = v[0];
  v.push_back(3);
  return a + b;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'a' borrows 'v[*]' and is used later (changed at line 26, used at line 27)
int also_when_the_names_swap(std::vector<int>& v) {
  if (v.size() < 2) return 0;
  int& a = v[0];
  int& b = v[1];
  v.push_back(3);
  return a + b;
}
