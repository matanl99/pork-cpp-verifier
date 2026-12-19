// pork-args: --silver
// std-trust: builtin
//
// capacity() and max_size() are only what the standard guarantees: at
// least size(), and at least what reserve() asked for while nothing could
// have lowered it. A followed vector keeps its capacity until a change that
// may reallocate.

#include <cassert>
#include <deque>
#include <utility>
#include <vector>

// rules: SLV-179
// expect: silver: assuming
bool at_least_size_and_reserved(int x) {
  std::vector<int> v{1, 2, 3};
  assert(v.capacity() >= 3);
  v.reserve(8);
  v.push_back(x);
  v.clear();
  assert(v.capacity() >= 8 && v.empty());
  return true;
}

// rules: SLV-179
// expect: stone: not silver (error): assertion
bool exact_capacity_is_not_known() {
  std::vector<int> v{1, 2, 3};
  assert(v.capacity() == 3);
  return true;
}

// rules: SLV-179
// expect: silver: assuming
bool shrink_to_fit_keeps_the_elements() {
  std::vector<int> v{1, 2, 3};
  v.reserve(10);
  v.shrink_to_fit();
  std::deque<int> d{4, 5};
  d.shrink_to_fit();
  assert(v.size() == 3 && v[2] == 3 && v.capacity() >= 3 && d.size() == 2 && d.max_size() >= 2);
  return true;
}

// rules: SLV-179
// expect: stone: not silver (error): assertion
bool shrink_to_fit_forgets_reserve() {
  std::vector<int> v{1, 2, 3};
  v.reserve(10);
  v.shrink_to_fit();
  assert(v.capacity() >= 10);
  return true;
}

// rules: SLV-179
// expect: silver: assuming
bool a_copy_keeps_the_source(int n) {
  std::vector<int> v{1};
  v.reserve(10);
  std::vector<int> w = v;
  assert(v.capacity() >= 10 && w.capacity() >= 1);
  return n > 0;
}

// rules: SLV-179
// expect: stone: not silver (error): assertion
bool std_swap_forgets_reserve() {
  std::vector<int> v{1};
  v.reserve(10);
  std::vector<int> w;
  std::swap(v, w);
  assert(v.capacity() >= 10);
  return true;
}

// The capacity of a parameter is not known, but it is the same in both
// calls.
// rules: SLV-179
// expect: silver: assuming
int same_capacity_twice(const std::vector<int>& v) {
  if (v.capacity() == 0) return 0;
  return 100 / static_cast<int>(v.capacity() > 1000 ? 1000 : v.capacity());
}

// pop_back and a resize that does not grow do not reallocate.
// rules: SLV-179
// expect: silver: assuming
bool kept_without_reallocation(std::vector<int>& v) {
  if (v.empty()) return true;
  const auto before = v.capacity();
  v.pop_back();
  v.resize(v.size());
  assert(before == v.capacity());
  return true;
}

// push_back may grow past the capacity.
// rules: SLV-179
// expect: stone: not silver (error): assertion
bool push_back_may_reallocate(std::vector<int>& v) {
  const auto before = v.capacity();
  v.push_back(1);
  assert(before == v.capacity());
  return true;
}

// insert is not followed: each capacity() is a new value.
// rules: SLV-179
// expect: stone: not silver (error): assertion
bool insert_is_not_followed(std::vector<int>& v) {
  const auto before = v.capacity();
  v.insert(v.begin(), 1);
  assert(before <= v.capacity());
  return true;
}
