// pork-args: --silver
//
// SLV-122: std::deque shares the sequence model of std::vector;
// push_front and pop_front move the elements.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cstddef>
#include <deque>
#include <string>
#include <vector>

using Queue = std::deque<int>;

// rules: SLV-122
// expect: silver: assuming
std::size_t enqueue(Queue& q, int x) {
  q.push_back(x);
  return q.size();
}

// rules: SLV-122
// expect: silver: assuming
int take(Queue& q) {
  if (q.empty()) return -1;
  const int x = q.front();
  q.pop_front();
  return x;
}

// rules: SLV-122
// expect: stone: not silver: precondition of 'std::deque::front': !empty()
int take_unchecked(Queue& q) {
  const int x = q.front();
  q.pop_front();
  return x;
}

// rules: SLV-122
// expect: stone: not silver: precondition of 'std::deque::pop_front': !empty()
void drop_first(Queue& q) { q.pop_front(); }

// push_front puts the new value first and moves the rest: v[3] is 2.
// rules: SLV-122
// expect: silver: assuming
int after_push_front() {
  const std::array<int, 3> table{4, 5, 6};
  Queue q{0, 1, 2};
  q.push_front(9);
  return table[q[3]] + table[q[1]];
}

// The new first element is 9.
// rules: SLV-122
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int new_first() {
  const std::array<int, 3> table{4, 5, 6};
  Queue q{0, 1, 2};
  q.push_front(9);
  return table[q[0]];
}

// pop_front moves the rest back: two elements are left.
// rules: SLV-122
// expect: stone: not silver: precondition of 'std::deque::operator[]': index < size()
int after_pop_front() {
  Queue q{9, 1, 2};
  q.pop_front();
  return q[2];
}

// rules: SLV-122
// expect: silver: assuming
int third(const Queue& q) {
  if (q.size() < 3) return 0;
  auto it = q.begin() + 2;
  return *it;
}

// rules: SLV-122
// expect: silver: assuming
bool contains(const Queue& q, int x) { return std::find(q.begin(), q.end(), x) != q.end(); }

// rules: SLV-122
// expect: silver: assuming
void order(Queue& q) { std::sort(q.begin(), q.end()); }

// rules: SLV-122
// expect: silver: assuming
std::size_t to_vector(const Queue& q) {
  std::vector<int> v(q.begin(), q.end());
  return v.size();
}

// rules: SLV-122
// expect: silver: assuming
std::size_t names(std::deque<std::string>& q) {
  q.push_front("first");
  return q.size();
}

// The reference stays on the old first element (7) in C++; the model
// would move it, so the function is not translated.
// rules: SLV-122
// expect: stone: not silver: cannot translate to C: std::deque::push_front while a reference or pointer to an element is held
int held_across_push_front() {
  Queue q{7};
  int& first = q[0];
  q.push_front(0);
  const std::array<int, 3> table{};
  return table[first];
}

// push_back does not move the elements: the reference reads 7.
// rules: SLV-122
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int held_across_push_back() {
  Queue q{7};
  int& last = q.back();
  q.push_back(0);
  const std::array<int, 3> table{};
  return table[last];
}
