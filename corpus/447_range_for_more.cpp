// STN-35: a range-for may be over std::list, std::forward_list and std::deque,
// and may have an
// init statement, which is checked as a statement before the loop. What the
// body may change while the loop runs is the loan model's (STN-62).
// std-trust: builtin

#include <deque>
#include <forward_list>
#include <list>
#include <vector>

int counter = 0;

// rules: STN-35
// expect: stone: assuming
int sum_list(const std::list<int>& l) {
  int s = 0;
  for (int x : l) s += x;
  return s;
}

// rules: STN-35
// expect: stone: assuming
void double_list(std::list<int>& l) {
  for (int& x : l) x *= 2;
}

// rules: STN-35
// expect: stone: assuming
int sum_deque(const std::deque<int>& d) {
  int s = 0;
  for (const int& x : d) s += x;
  return s;
}

// rules: STN-35
// expect: stone: assuming
int sum_forward(const std::forward_list<int>& l) {
  int s = 0;
  for (const int x : l) s += x;
  return s;
}

// The body grows the forward_list the loop iterates.
// rules: STN-62
// expect: not-stone: loans: changes 'l' while the range-for iterator borrows 'l[*]'
void grow_forward(std::forward_list<int>& l) {
  for (const int x : l) l.push_front(x);
}

// rules: STN-35
// expect: stone: assuming
int weighted(const std::vector<int>& v) {
  int s = 0;
  for (int k = 2; int x : v) s += k * x;
  return s;
}

// The init statement owns the range.
// rules: STN-35, STN-151
// expect: stone: assuming
int local_range() {
  int s = 0;
  for (std::vector<int> v{1, 2, 3}; int x : v) s += x;
  return s;
}

// The body changes the list the loop iterates.
// rules: STN-62
// expect: not-stone: loans: changes 'l' while the range-for iterator borrows 'l[*]'
int clear_inside(std::list<int>& l) {
  int s = 0;
  for (int x : l) {
    s += x;
    l.clear();
  }
  return s;
}

// The init statement names a reference to v; the body grows v.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while the range-for iterator borrows 'v[*]'
int grow_inside(std::vector<int>& v) {
  int s = 0;
  for (auto& w = v; int x : w) {
    s += x;
    v.push_back(x);
  }
  return s;
}

// The init statement is checked like any statement.
// rules: STN-35
// expect: not-stone: uses variable 'counter' with static storage
int global_init(const std::vector<int>& v) {
  int s = 0;
  for (counter = 1; int x : v) s += x;
  return s;
}

// rules: STN-17
// expect: not-stone: local variable 'k' may be read before it is assigned
int uninitialised_init(const std::vector<int>& v) {
  int s = 0;
  for (int k; int x : v) s += k * x;
  return s;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"sum_list", [] { return sum_list(std::list<int>{1, 2, 3}) == 6 ? 0 : 1; }},
    {"sum_forward", [] { return sum_forward(std::forward_list<int>{1, 2, 3}) == 6 ? 0 : 1; }},
    {"double_list", [] {
       std::list<int> l{1, 2};
       double_list(l);
       return l.front() == 2 && l.back() == 4 ? 0 : 1;
     }},
    {"sum_deque", [] { return sum_deque(std::deque<int>{4, 5}) == 9 ? 0 : 1; }},
    {"weighted", [] { return weighted(std::vector<int>{1, 2}) == 6 ? 0 : 1; }},
    {"local_range", [] { return local_range() == 6 ? 0 : 1; }},
    {"clear_inside", [] {
       std::list<int> l{1, 2, 3};
       return clear_inside(l) >= 0 ? 0 : 1;
     }},
    {"grow_inside", [] {
       std::vector<int> v{1, 2, 3};
       return grow_inside(v) >= 0 ? 0 : 1;
     }})
#endif
