// std-trust: builtin
// A call with a side effect may be the whole condition of a do-while and a
// for, as of a while (STN-21): the condition is evaluated whole before the
// next iteration. Loans and ranges are checked as before.
#include <algorithm>
#include <array>
#include <iostream>
#include <string>
#include <vector>

// rules: STN-21
// expect: stone: assuming std::next_permutation
int orderings(std::vector<int> items) {
  std::ranges::sort(items);
  int count = 0;
  do {
    ++count;
  } while (std::next_permutation(items.begin(), items.end()));
  return count;
}

// rules: STN-21
// expect: stone: assuming std::basic_string::begin, std::basic_string::end, std::prev_permutation
int backwards(std::string word) {
  int count = 0;
  do {
    ++count;
  } while (std::prev_permutation(word.begin(), word.end()));
  return count;
}

// rules: STN-21
// expect: stone: assuming std::array::begin, std::array::end, std::next_permutation
int bounded(std::array<int, 4> slots) {
  int steps = 0;
  for (; steps < 6 && std::next_permutation(slots.begin(), slots.end()); ++steps) {
  }
  return steps;
}

// rules: STN-21
// expect: stone: assuming std::ranges::next_permutation
int ranged(std::vector<int> items) {
  int count = 0;
  do {
    ++count;
  } while (std::ranges::next_permutation(items).found);
  return count;
}

// Two containers: the range is not one object.
// rules: STN-21
// expect: not-stone: loans: the range (first, last) of 'std::next_permutation'
int mixed(std::vector<int> left, std::vector<int> right) {
  int count = 0;
  do {
    ++count;
  } while (std::next_permutation(left.begin(), right.end()));
  return count;
}

// An iterator kept across a growth of the vector.
// rules: STN-21
// expect: not-stone: loans: changes 'items' while 'start' borrows
int stale(std::vector<int> items) {
  int count = 0;
  auto start = items.begin();
  do {
    ++count;
    items.push_back(count);
  } while (std::next_permutation(start, items.end()));
  return count;
}

// Two writing calls in one unsequenced comparison.
// rules: STN-21
// expect: not-stone: side effect inside expression
int twice(std::vector<int> items) {
  int count = 0;
  do {
    ++count;
  } while (std::next_permutation(items.begin(), items.end()) ==
           std::prev_permutation(items.begin(), items.end()));
  return count;
}

// Input in a do-while condition stays outside STN-171's forms (if, while,
// for): only the STN-21 call is new here.
// rules: STN-21, STN-171
// expect: not-stone: reads from std::cin inside an expression
int read_until_fail() {
  int value = 0;
  int count = 0;
  do {
    ++count;
  } while (std::cin >> value);
  return count;
}

// rules: STN-21, STN-171
// expect: not-stone: reads from std::cin inside an expression
int read_some() {
  int value = 0;
  int count = 0;
  do {
    ++count;
  } while (count < 3 && std::cin >> value);
  return count;
}
