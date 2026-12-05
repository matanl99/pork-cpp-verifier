// P-7: std::ranges::subrange är en vy (gsl::Pointer, lånevärde) och betros
// som std::span. Konstruktorn läser intervallet (STN-135), och begin()/end()
// ger kopior av de lagrade iteratorerna utan att ändra något
// ([range.subrange.access]): resultatet pekar dit subranget pekar.
// Lånemodellen underkänner fortfarande en ändring av behållaren medan
// subranget eller en iterator ur det lever.

#include <ranges>
#include <vector>

// rules: STN-62, STN-4
// expect: stone: assuming
// loans: ok
int sum_sub_const(const std::vector<int>& v) {
  int s = 0;
  for (int x : std::ranges::subrange{v.begin(), v.end()}) s += x;
  return s;
}

// rules: STN-62, STN-4
// expect: stone: assuming
// loans: ok
int sum_sub(std::vector<int>& v) {
  int s = 0;
  for (int x : std::ranges::subrange{v.begin(), v.end()}) s += x;
  return s;
}

// Säker (storleken ändras inte), men skrivningen till elementen medan
// iteratorn lånar dem underkänns.
// rules: STN-62
// expect: not-stone: loans: changes 'v[*]' while the range-for iterator borrows 'what 'v' holds[*]' and is used later
// loans: rejected: changes 'v[*]' while the range-for iterator borrows 'what 'v' holds[*]' and is used later
void write_elems(std::vector<int>& v) {
  for (int& x : std::ranges::subrange{v.begin(), v.end()}) x = 0;
}

// v kan omallokera medan loopen går.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while the range-for iterator borrows 'v[*]' and is used later
// loans: rejected: changes 'v' while the range-for iterator borrows 'v[*]' and is used later
void grow_in_loop(std::vector<int>& v) {
  for (int x : std::ranges::subrange{v.begin(), v.end()}) v.push_back(x);
}

// Subranget överlever en ändring av v.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 's' borrows 'v[*]' and is used later
// loans: rejected: changes 'v' while 's' borrows 'v[*]' and is used later
int stale_subrange(std::vector<int>& v) {
  auto s = std::ranges::subrange{v.begin(), v.end()};
  v.push_back(1);
  int t = 0;
  for (int x : s) t += x;
  return t;
}

// Iteratorn ur subranges begin() dinglar efter clear.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]' and is used later
// loans: rejected: changes 'v' while 'it' borrows 'v[*]' and is used later
int stale_begin(std::vector<int>& v) {
  if (v.empty()) return 0;
  auto s = std::ranges::subrange{v.begin(), v.end()};
  auto it = s.begin();
  v.clear();
  v.shrink_to_fit();
  return *it;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"sum_sub_const", [] { const std::vector<int> v{1, 2, 3}; return sum_sub_const(v) == 6 ? 0 : 1; }},
    {"sum_sub", [] { std::vector<int> v{1, 2, 3}; return sum_sub(v) == 6 ? 0 : 1; }})
#endif
