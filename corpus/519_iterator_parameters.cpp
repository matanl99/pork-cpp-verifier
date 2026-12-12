// STN-77: a function of the program may take std iterators by value.
// Parameters of one iterator type point into one object; the caller shall
// give iterators into one object, and they are then a range, not aliasing.
// std-trust: builtin
#include <algorithm>
#include <string>
#include <utility>
#include <vector>

using Pos = std::vector<int>::iterator;

// rules: STN-77
// expect: stone
int positives(Pos first, Pos last) {
  int n = 0;
  while (!(first == last)) {
    if (*first > 0) ++n;
    ++first;
  }
  return n;
}

template <class It>
// rules: STN-77
// expect: sort_range<__gnu_cxx::__normal_iterator<int *, std::vector<int>>>: stone: assuming std::sort
void sort_range(It first, It last) {
  std::sort(first, last);
}

// rules: STN-77
// expect: stone
void copy_last_to_first(Pos first, Pos last) {
  if (first != last) *first = *(last - 1);
}

// rules: STN-77
// expect: stone: assuming
int count_scores(std::vector<int>& scores) { return positives(scores.begin(), scores.end()); }

// rules: STN-77
// expect: stone: assuming
int sorted_first(std::vector<int>& scores) {
  sort_range(scores.begin(), scores.end());
  return scores.empty() ? 0 : scores[0];
}

// rules: STN-77
// expect: stone: assuming
void rotate_in(std::vector<int>& scores) { copy_last_to_first(scores.begin(), scores.end()); }

// rules: STN-77
// expect: not-stone: the iterator arguments 1 and 2 of 'positives' are 'home[*]' and 'away[*]', which are not known to be the same object
int mixed(std::vector<int>& home, std::vector<int>& away) { return positives(home.begin(), away.end()); }

// rules: STN-77
// expect: not-stone: loans: changes 'scores' while 'end' borrows 'scores[*]'
void stale_end(std::vector<int>& scores) {
  auto end = scores.end();
  scores.push_back(1);
  auto begin = scores.begin();
  copy_last_to_first(begin, end);
}

using Name = std::vector<std::string>::iterator;
// Inside, two parameters of one type may be the same element: a self move.
// rules: STN-77
// expect: not-stone: may be the same object and one is changed
void take_name(Name to, Name from) { *to = std::move(*from); }

using Row = std::vector<std::vector<int>>::iterator;
// rules: STN-77
// expect: not-stone: loans: changes 'to[*]' while 'cell' borrows 'to[*][*]'
void grow_row(Row to, Row from) {
  auto cell = (*to).begin();
  (*from).push_back(1);
  if (cell != (*to).end()) *cell = 2;
}

// A position of its own: the caller may not give one into the container.
// rules: STN-77
// expect: stone: assuming
void append_from(std::vector<int>& scores, Pos at) {
  scores.push_back(*at);
  scores.push_back(*at);
}
// rules: STN-77
// expect: not-stone: operands 'scores' and 'scores[*]' of the call to 'append_from' may be the same object
void append_own(std::vector<int>& scores) {
  if (!scores.empty()) append_from(scores, scores.begin());
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"count_scores", [] { std::vector<int> v{1, -2, 3}; return count_scores(v) == 2 ? 0 : 1; }},
               {"count_scores#empty", [] { std::vector<int> v; return count_scores(v) == 0 ? 0 : 1; }},
               {"sorted_first", [] { std::vector<int> v{3, 1, 2}; return sorted_first(v) == 1 ? 0 : 1; }},
               {"rotate_in", [] {
                  std::vector<int> v{1, 7, 3};
                  rotate_in(v);
                  return v[0] == 3 ? 0 : 1;
                }},
               {"append_own", [] {
                  std::vector<int> v{4};
                  append_own(v);
                  return 0;
                }})
#endif
