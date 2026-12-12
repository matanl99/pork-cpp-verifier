// pork-args: --silver
//
// SLV-126: std::list's own operations, and std::forward_list.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <forward_list>
#include <iterator>
#include <list>

using Scores = std::list<int>;
using Chain = std::forward_list<int>;

// sort puts 0, 1, 2, 9 in order: the first and third are 0 and 2.
// rules: SLV-126
// expect: silver: assuming
int lowest_after_sort() {
  const std::array<int, 3> table{};
  Scores s{2, 9, 0, 1};
  s.sort();
  return table[s.front()] + table[*std::next(s.begin(), 2)];
}

// rules: SLV-126
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int highest_after_sort() {
  const std::array<int, 3> table{};
  Scores s{2, 9, 0, 1};
  s.sort();
  return table[s.back()];
}

// rules: SLV-126
// expect: silver: assuming
int first_after_reverse() {
  const std::array<int, 3> table{};
  Scores s{9, 1, 2};
  s.reverse();
  return table[s.front()];
}

// remove takes both 9s and says how many.
// rules: SLV-126
// expect: silver: assuming
int after_remove() {
  const std::array<int, 3> table{};
  Scores s{9, 1, 9, 2};
  const std::size_t gone = s.remove(9);
  return table[s.back()] + table[gone];
}

// rules: SLV-126
// expect: silver: assuming
int after_unique() {
  const std::array<int, 3> table{};
  Scores s{1, 1, 2, 2, 2};
  s.unique();
  return table[s.size()];
}

// splice moves m in at the second place and empties it.
// rules: SLV-126
// expect: silver: assuming
int after_splice() {
  const std::array<int, 3> table{};
  Scores s{0, 2};
  Scores m{1, 1};
  s.splice(std::next(s.begin()), m);
  return table[*std::next(s.begin(), 2)] + table[m.size()];
}

// merge keeps the order: 0, 1, 2, 9.
// rules: SLV-126
// expect: silver: assuming
int after_merge() {
  const std::array<int, 3> table{};
  Scores s{0, 2};
  Scores m{1, 9};
  s.merge(m);
  return table[*std::next(s.begin(), 2)] + table[m.size()];
}

// rules: SLV-126
// expect: stone: not silver: precondition of 'std::list::merge': *this is sorted
int merge_unsorted() {
  Scores s{2, 0};
  Scores m{1};
  s.merge(m);
  return s.front();
}

// rules: SLV-126
// expect: stone: not silver: cannot translate to C: std::list::sort while an iterator, reference or pointer into the list is held
int first_held_across_sort(Scores& s) {
  if (s.empty()) return 0;
  auto first = s.begin();
  s.sort();
  return *first;
}

// rules: SLV-126
// expect: silver: assuming
int chain_front(const Chain& c) { return c.empty() ? 0 : c.front(); }

// rules: SLV-126
// expect: stone: not silver: precondition of 'std::forward_list::front': !empty()
int chain_front_unchecked(const Chain& c) { return c.front(); }

// rules: SLV-126
// expect: silver: assuming
int insert_second() {
  const std::array<int, 3> table{};
  Chain c{0, 9};
  auto it = c.insert_after(c.begin(), 2);
  return table[*it] + table[c.front()];
}

// before_begin: insert_after puts 1 first.
// rules: SLV-126
// expect: silver: assuming
int insert_first() {
  const std::array<int, 3> table{};
  Chain c{9};
  c.insert_after(c.before_begin(), 1);
  return table[c.front()];
}

// rules: SLV-126
// expect: silver: assuming
int erase_second() {
  const std::array<int, 3> table{};
  Chain c{0, 9, 1};
  c.erase_after(c.begin());
  return table[*std::next(c.begin())];
}

// A list of one element has nothing after begin().
// rules: SLV-126
// expect: stone: not silver: precondition of 'std::forward_list::erase_after': the iterator after pos is dereferenceable
int erase_after_first(Chain& c) {
  if (c.empty()) return 0;
  c.erase_after(c.begin());
  return 1;
}

// rules: SLV-126
// expect: stone: not silver: precondition of 'std::forward_list::iterator::operator*': it != end()
int before_the_first(Chain& c) { return *c.before_begin(); }

// rules: SLV-126
// expect: silver: assuming
int length(const Chain& c) {
  int n = 0;
  for (auto it = c.before_begin(); std::next(it) != c.end(); ++it) n += 1;
  return n;
}
