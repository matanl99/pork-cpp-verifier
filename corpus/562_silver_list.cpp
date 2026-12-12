// pork-args: --silver
//
// SLV-123: std::list with the sequence model. Operations that move
// elements are translated only when the function holds no other iterator,
// reference or pointer into the list.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cstddef>
#include <iterator>
#include <list>
#include <vector>

using Tasks = std::list<int>;

// rules: SLV-123
// expect: silver: assuming
std::size_t schedule(Tasks& t, int urgent, int later) {
  t.push_front(urgent);
  t.push_back(later);
  return t.size();
}

// rules: SLV-123
// expect: silver: assuming
int next_task(Tasks& t) {
  if (t.empty()) return -1;
  const int x = t.front();
  t.pop_front();
  return x;
}

// rules: SLV-123
// expect: stone: not silver: precondition of 'std::list::front': !empty()
int next_task_unchecked(Tasks& t) {
  const int x = t.front();
  t.pop_front();
  return x;
}

// rules: SLV-123
// expect: silver: assuming
int second(const Tasks& t) {
  if (t.size() < 2) return 0;
  return *std::next(t.begin());
}

// rules: SLV-123
// expect: stone: not silver: precondition of 'std::list::iterator::next': the result is in [begin(), end()]
int second_unchecked(const Tasks& t) { return *std::next(t.begin()); }

// rules: SLV-123
// expect: silver: assuming
int last(const Tasks& t) {
  if (t.empty()) return 0;
  return *std::prev(t.end());
}

// rules: SLV-123
// expect: silver: assuming
bool pending(const Tasks& t, int x) { return std::find(t.begin(), t.end(), x) != t.end(); }

// rules: SLV-123
// expect: silver: assuming
std::size_t as_vector(const Tasks& t) {
  std::vector<int> v(t.begin(), t.end());
  return v.size();
}

// push_front puts 9 first and pop_back drops 2: the last is 1.
// rules: SLV-123
// expect: silver: assuming
int order() {
  const std::array<int, 3> table{4, 5, 6};
  Tasks t{0, 1, 2};
  t.push_front(9);
  t.pop_back();
  return table[t.back()];
}

// rules: SLV-123
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int order_first() {
  const std::array<int, 3> table{4, 5, 6};
  Tasks t{0, 1, 2};
  t.push_front(9);
  return table[t.front()];
}

// The iterator takes the result of erase.
// rules: SLV-123
// expect: silver: assuming
std::size_t drop_done(Tasks& t) {
  auto it = t.begin();
  if (it != t.end()) it = t.erase(it);
  return t.size();
}

// rules: SLV-123
// expect: silver: assuming
std::size_t insert_first(Tasks& t, int x) {
  auto it = t.begin();
  it = t.insert(it, x);
  return t.size();
}

// it still refers to the old first element in C++ (7); the model would
// move it, so the function is not translated.
// rules: SLV-123
// expect: stone: not silver: cannot translate to C: std::list::insert while an iterator, reference or pointer into the list is held
int insert_before_held() {
  Tasks t{7};
  auto it = t.begin();
  t.insert(it, 0);
  const std::array<int, 3> table{};
  return table[*it];
}

// rules: SLV-123
// expect: stone: not silver: cannot translate to C: std::list::push_front while an iterator, reference or pointer into the list is held
int reference_held() {
  Tasks t{7};
  int& last = t.back();
  t.push_front(0);
  const std::array<int, 3> table{};
  return table[last];
}
