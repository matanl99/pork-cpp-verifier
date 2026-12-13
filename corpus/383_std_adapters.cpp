// Inbyggd std-trust (STN-4): jämförelseobjekt med typargument
// (`std::greater<int>`, `std::less_equal<int>` ...) och behållaradaptrarna
// std::priority_queue, std::queue och std::stack (med std::deque under).
// top()/front() lånar behållaren; push/pop ändrar den. Ett lån som lever
// över en ändring underkänns av lånemodellen. Den genomskinliga formen
// `std::greater<>` är en värdetyp genom STN-4 (void, korpus 384).
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <queue>
#include <stack>
#include <vector>

// --- godtas

// rules: STN-4
// expect: stone: assuming
int smallest_three(const std::vector<int>& xs) {
  std::priority_queue<int, std::vector<int>, std::greater<int>> q;
  for (const int x : xs) q.push(x);
  int sum = 0;
  int k = 0;
  while (!q.empty() && k < 3) {
    sum += q.top();
    q.pop();
    ++k;
  }
  return sum;
}
// rules: STN-4
// expect: stone: assuming
int largest(const std::vector<int>& xs) {
  std::priority_queue<int> q(xs.begin(), xs.end());
  if (q.empty()) return 0;
  return q.top();
}
// rules: STN-4
// expect: stone: assuming
int top_copy_then_pop(std::priority_queue<int>& q) {
  if (q.empty()) return 0;
  const int t = q.top();
  q.pop();
  return t;
}
// rules: STN-4
// expect: stone: assuming
int fifo_sum(const std::vector<int>& xs) {
  std::queue<int> q;
  for (const int x : xs) q.push(x);
  int s = 0;
  while (!q.empty()) {
    s += q.front();
    q.pop();
  }
  return s;
}
// rules: STN-4
// expect: stone: assuming
int lifo_last(const std::vector<int>& xs) {
  std::stack<int> s;
  for (const int x : xs) s.push(x);
  if (s.empty()) return 0;
  return s.top();
}
// rules: STN-4
// expect: stone: assuming
bool comparisons(int a, int b) {
  const bool g = std::greater<int>{}(a, b);
  const bool le = std::less_equal<int>()(a, b);
  const bool ge = std::greater_equal<int>()(a, b);
  const bool eq = std::equal_to<int>()(a, b);
  const bool ne = std::not_equal_to<int>()(a, b);
  return g != le && ge != (a < b) && eq != ne;
}
// rules: STN-4
// expect: stone: assuming
void sort_descending(std::vector<int>& v) {
  std::sort(v.begin(), v.end(), std::greater<int>());
}

// --- underkänns

// rules: STN-4, STN-62
// expect: not-stone: loans: changes 'q' while 't' borrows 'q[*]' and is used later (changed at line 87, used at line 88)
int top_then_pop(std::priority_queue<int>& q) {
  const int& t = q.top();
  q.pop();
  return t;
}
// rules: STN-4, STN-62
// expect: not-stone: loans: changes 'q' while 't' borrows 'q[*]' and is used later (changed at line 94, used at line 95)
int top_then_push(std::priority_queue<int>& q) {
  const int& t = q.top();
  q.push(t + 1);
  return t;
}
// rules: STN-4, STN-62
// expect: not-stone: loans: changes 'q' while 'f' borrows 'q[*]' and is used later (changed at line 101, used at line 102)
int front_then_push(std::queue<int>& q) {
  const int& f = q.front();
  q.push(3);
  return f;
}
// rules: STN-4, STN-62
// expect: not-stone: loans: changes 's' while 't' borrows 's[*]' and is used later (changed at line 108, used at line 109)
int stack_top_then_pop(std::stack<int>& s) {
  int& t = s.top();
  s.pop();
  return t;
}
// Anropet som hela returvärdet: argumenten är T&& (STN-25), och sidoeffekts-
// regeln tillåter det där.
// rules: STN-4
// expect: stone: assuming
bool transparent(int a, int b) {
  return std::greater<>{}(a, b);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"smallest_three", [] { return smallest_three({5, 1, 4, 2, 3}) == 6 ? 0 : 1; }},
    {"largest", [] { return largest({5, 1, 9, 2}) == 9 ? 0 : 1; }},
    {"top_copy_then_pop", [] {
       std::priority_queue<int> q;
       for (int i = 0; i < 40; ++i) q.push(i);
       return top_copy_then_pop(q) == 39 ? 0 : 1;
     }},
    {"fifo_sum", [] { return fifo_sum({1, 2, 3}) == 6 ? 0 : 1; }},
    {"lifo_last", [] { return lifo_last({1, 2, 3}) == 3 ? 0 : 1; }},
    {"comparisons", [] { return comparisons(1, 2) == comparisons(1, 2) ? 0 : 1; }},
    {"sort_descending", [] {
       std::vector<int> v{1, 3, 2};
       sort_descending(v);
       return v[0] == 3 ? 0 : 1;
     }},
    {"top_then_pop", [] {
       std::priority_queue<int> q;
       q.push(1);
       return top_then_pop(q) == 1 ? 0 : 1;
     }},
    {"top_then_push", [] {
       std::priority_queue<int> q;
       for (int i = 0; i < 4; ++i) q.push(i);
       return top_then_push(q) == 3 ? 0 : 1;
     }},
    {"front_then_push", [] {
       std::queue<int> q;
       for (int i = 0; i < 600; ++i) q.push(i);
       for (int i = 0; i < 599; ++i) q.pop();
       return front_then_push(q) == 599 ? 0 : 1;
     }},
    {"stack_top_then_pop", [] {
       std::stack<int> s;
       s.push(1);
       return stack_top_then_pop(s) == 1 ? 0 : 1;
     }})
#endif
