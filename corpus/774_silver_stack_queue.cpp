// pork-args: --silver
// std-trust: builtin
//
// SLV-168: std::stack and std::queue are their container: a stack adds
// and removes at the end, a queue adds at the end and removes at the front.

#include <pork/annotations.hpp>
#include <queue>
#include <stack>
#include <vector>

// rules: SLV-168
// expect: silver
int expect_value(int x, int wanted) {
  PORK_PRE(x == wanted);
  return x;
}

// rules: SLV-168
// expect: silver: assuming
int last_in_first_out() {
  std::stack<int> s;
  s.push(1);
  s.push(2);
  s.push(3);
  int a = s.top();
  s.pop();
  int b = s.top();
  return expect_value(a, 3) + expect_value(b, 2) + expect_value(static_cast<int>(s.size()), 2);
}

// rules: SLV-168
// expect: silver: assuming
int first_in_first_out() {
  std::queue<int> q;
  q.push(1);
  q.push(2);
  q.push(3);
  int a = q.front();
  q.pop();
  int b = q.front();
  return expect_value(a, 1) + expect_value(b, 2) + expect_value(q.back(), 3);
}

// rules: SLV-168
// expect: stone: not silver: precondition of 'expect_value'
int first_in_first_out_wrong() {
  std::queue<int> q;
  q.push(1);
  q.push(2);
  q.pop();
  return expect_value(q.front(), 1);
}

// rules: SLV-168
// expect: stone: not silver: precondition of 'std::stack::top': !empty()
int top_of_empty() {
  std::stack<int> s;
  return s.top();
}

// rules: SLV-168
// expect: stone: not silver: precondition of 'std::queue::pop': !empty()
void pop_unchecked(std::queue<int>& q) { q.pop(); }

// rules: SLV-168
// expect: silver: assuming
int pop_checked(std::stack<int, std::vector<int>>& s) {
  if (s.empty()) return 0;
  int t = s.top();
  s.pop();
  return t;
}

// rules: SLV-168
// expect: silver: assuming
int peek(const std::queue<int>& q) { return q.empty() ? 0 : q.front(); }
