// std-trust: builtin
// An iterator assigned anew is not the stale one (STN-62): the defaulted
// assignment of a std iterator replaces its value, and `it = v.insert(it,
// x)` replaces the position with the result, as `it = c.erase(it)` does.
#include <cstddef>
#include <iterator>
#include <set>
#include <vector>

// rules: STN-62
// expect: stone: assuming std::vector
void insert_each(std::vector<int>& values, const std::vector<int>& more) {
  auto at = values.begin();
  for (int m : more) {
    at = values.insert(at, m);
    ++at;
  }
}

// rules: STN-62
// expect: stone: assuming std::vector
void emplace_front_each(std::vector<int>& values, const std::vector<int>& more) {
  auto at = values.begin();
  for (int m : more) at = values.emplace(at, m);
}

// The old iterator is read before the growth, a fresh begin() after it.
// rules: STN-62
// expect: stone: assuming std::vector
int first_after_growth(std::vector<int>& values) {
  auto at = values.begin();
  values.push_back(*at);
  at = values.begin();
  return *at;
}

// A fresh end() as the hint after a growth.
// rules: STN-62
// expect: stone: assuming std::vector
void append_at_end(std::vector<int>& values) {
  auto at = values.begin();
  values.push_back(1);
  at = values.end();
  values.insert(at, 2);
}

// A set's hint, refreshed after clear().
// rules: STN-62
// expect: stone: assuming std::set::begin
void refill(std::set<int>& keys) {
  auto hint = keys.begin();
  keys.insert(hint, 0);
  keys.clear();
  hint = keys.end();
  keys.insert(hint, 1);
}

// Reassigned to another container: the old loan ends.
// rules: STN-62
// expect: stone: assuming std::vector
int moved_over(std::vector<int>& left, std::vector<int>& right) {
  auto at = left.begin();
  right.push_back(*at);
  at = right.begin();
  left.push_back(1);
  return *at;
}

// --- Rejected ---

// A copy kept from before keeps its loan.
// rules: STN-62
// expect: not-stone: loans: changes 'values' while 'old' borrows 'values[*]'
int stale_copy(std::vector<int>& values) {
  auto at = values.begin();
  auto old = at;
  at = values.insert(at, 1);
  return *old;
}

// The hint is reused without the result.
// rules: STN-62
// expect: not-stone: loans: changes 'values' while 'at' borrows 'values[*]'
void reused_hint(std::vector<int>& values, const std::vector<int>& more) {
  auto at = values.begin();
  for (int m : more) values.insert(at, m);
}

// The right-hand side reads the stale iterator.
// rules: STN-62
// expect: not-stone: loans: changes 'values' while 'at' borrows 'values[*]'
int advanced_stale(std::vector<int>& values) {
  auto at = values.begin();
  values.push_back(0);
  at = std::next(at);
  return *at;
}

// Assigned on one path only.
// rules: STN-62
// expect: not-stone: loans: changes 'values' while 'at' borrows 'values[*]'
int maybe_fresh(std::vector<int>& values, bool fresh) {
  auto at = values.begin();
  values.push_back(0);
  if (fresh) at = values.begin();
  return *at;
}

// The result goes to another variable: the hint itself is stale.
// rules: STN-62
// expect: not-stone: loans: changes 'values' while 'at' borrows 'values[*]'
int result_elsewhere(std::vector<int>& values) {
  auto at = values.begin();
  auto inserted = values.begin();
  inserted = values.insert(at, 1);
  return *at + *inserted;
}

// The hint points into another container.
// rules: STN-62
// expect: not-stone: loans: the iterator argument of 'std::vector<int>::insert' must point into 'values'
int wrong_owner(std::vector<int>& values, std::vector<int>& other) {
  auto at = other.begin();
  at = values.insert(at, 1);
  return *at;
}
