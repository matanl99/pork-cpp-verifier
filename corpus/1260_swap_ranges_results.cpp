// std-trust: builtin
// STN-62: std::ranges::swap_ranges gives a position in each range, and
// std::swap_ranges a position in the second range ([alg.swap]).
#include <algorithm>
#include <vector>

// rules: STN-62
// expect: stone: assuming
int second_at_end(std::vector<int>& ours, std::vector<int>& theirs) {
  auto r = std::ranges::swap_ranges(ours, theirs);
  return r.in2 == theirs.end() ? 0 : 1;
}

// rules: STN-62
// expect: stone: assuming
int first_at_end(std::vector<int>& ours, std::vector<int>& theirs) {
  auto r = std::ranges::swap_ranges(ours.begin(), ours.end(), theirs.begin(), theirs.end());
  return r.in1 == ours.end() ? 0 : 1;
}

// rules: STN-62
// expect: not-stone: loans: compares
int first_against_theirs(std::vector<int>& ours, std::vector<int>& theirs) {
  auto r = std::ranges::swap_ranges(ours, theirs);
  return r.in1 == theirs.end() ? 0 : 1;
}

// rules: STN-62
// expect: not-stone: loans: changes 'theirs' while 'r' borrows
int theirs_grown(std::vector<int>& ours, std::vector<int>& theirs) {
  auto r = std::ranges::swap_ranges(ours, theirs);
  theirs.push_back(1);
  return r.in2 == theirs.end() ? 0 : 1;
}

// rules: STN-62
// expect: stone: assuming
int ours_grown(std::vector<int>& ours, std::vector<int>& theirs) {
  auto r = std::ranges::swap_ranges(ours, theirs);
  ours.push_back(1);
  return r.in2 == theirs.end() ? 0 : 1;
}

// rules: STN-62
// expect: stone: assuming
int classic_in_second(std::vector<int>& ours, std::vector<int>& theirs) {
  if (theirs.size() < ours.size()) return 0;
  auto stop = std::swap_ranges(ours.begin(), ours.end(), theirs.begin());
  return stop == theirs.end() ? 0 : 1;
}

// rules: STN-62
// expect: not-stone: loans: compares
int classic_against_ours(std::vector<int>& ours, std::vector<int>& theirs) {
  if (theirs.size() < ours.size()) return 0;
  auto stop = std::swap_ranges(ours.begin(), ours.end(), theirs.begin());
  return stop == ours.end() ? 0 : 1;
}
