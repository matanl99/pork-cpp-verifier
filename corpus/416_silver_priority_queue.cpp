// pork-args: --silver
// std-trust: builtin
//
// SLV-103: std::priority_queue över std::vector, med std::less eller
// std::greater (<T>, <>, std::ranges::) på heltal och std::pair av dem.
// Fallen räknar med vilket element top() ger: en division med noll ska
// hittas när modellen ger fel element och inte annars.
#include <cassert>
#include <functional>
#include <queue>
#include <utility>
#include <vector>

// std::less: top() är det största.
// rules: SLV-103
// expect: silver: assuming std::priority_queue::priority_queue
int max_first() {
  std::priority_queue<int> q;
  q.push(3);
  q.push(9);
  q.push(5);
  return 100 / (q.top() - 3) + 100 / (q.top() - 5);
}
// rules: SLV-103
// expect: stone: not silver: division by zero
int max_first_bad() {
  std::priority_queue<int> q;
  q.push(3);
  q.push(9);
  q.push(5);
  return 100 / (q.top() - 9);
}
// pop() tar bort det största; nästa top() är det näst största.
// rules: SLV-103
// expect: stone: not silver: division by zero
int pop_then_top() {
  std::priority_queue<int> q;
  q.push(3);
  q.push(9);
  q.push(5);
  q.pop();
  return 100 / (q.top() - 5);
}
// std::greater: top() är det minsta.
// rules: SLV-103
// expect: stone: not silver: division by zero
int min_first() {
  std::priority_queue<int, std::vector<int>, std::greater<int>> q;
  q.push(4);
  q.push(2);
  q.push(8);
  return 100 / (q.top() - 2);
}
// rules: SLV-103
// expect: silver: assuming std::priority_queue::priority_queue
int min_first_transparent() {
  std::priority_queue<int, std::vector<int>, std::greater<>> q;
  q.push(4);
  q.push(2);
  q.push(8);
  return 100 / (q.top() - 4) + 100 / (q.top() - 8);
}
// Godtyckliga värden: top() är aldrig mindre än något av dem.
// rules: SLV-103
// expect: silver: assuming std::priority_queue::priority_queue
int top_is_max(int a, int b) {
  std::priority_queue<int, std::vector<int>, std::ranges::less> q;
  q.push(a);
  q.push(b);
  assert(q.top() >= a && q.top() >= b);
  return q.top();
}
// std::pair ordnas lexikografiskt; emplace(a, b) bygger paret.
// rules: SLV-103
// expect: stone: not silver: division by zero
int pair_min() {
  using Entry = std::pair<int, int>;
  std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> q;
  q.emplace(5, 1);
  q.emplace(2, 7);
  q.emplace(2, 3);
  return 100 / (q.top().second - 3);
}
// rules: SLV-103
// expect: stone: not silver: division by zero
int pair_max() {
  std::priority_queue<std::pair<int, int>> q;
  q.emplace(5, 1);
  q.emplace(2, 7);
  q.emplace(5, 4);
  return 100 / (q.top().second - 4);
}
// size() och empty().
// rules: SLV-103
// expect: silver: assuming std::priority_queue::empty
int sizes() {
  std::priority_queue<int> q;
  q.push(1);
  q.push(1);
  q.pop();
  return q.empty() ? 0 : 100 / static_cast<int>(q.size());
}
// [priqueue.members]: top() och pop() på en tom kö.
// rules: SLV-103
// expect: stone: not silver: precondition of 'std::priority_queue::top': !empty()
int top_empty() {
  std::priority_queue<int> q;
  return q.top();
}
// rules: SLV-103
// expect: stone: not silver: precondition of 'std::priority_queue::pop': !empty()
void pop_empty() {
  std::priority_queue<int> q;
  q.pop();
}
// rules: SLV-103
// expect: stone: not silver: precondition of 'std::priority_queue::pop': !empty()
void pop_twice() {
  std::priority_queue<int> q;
  q.push(1);
  q.pop();
  q.pop();
}
// <= är ingen strikt svag ordning: Stone underkänner den redan (STN-177), så
// Silvers eget skäl (SLV-103) nås inte här.
// rules: SLV-103, STN-177
// expect: not-stone: local variable 'q' has type std::priority_queue<int, std::vector<int>, std::less_equal<int>> (std::priority_queue<int, std::vector<int>, std::less_equal<int>> orders by std::less_equal<int>, which is not a strict weak ordering
int less_equal_queue() {
  std::priority_queue<int, std::vector<int>, std::less_equal<int>> q;
  q.push(1);
  return q.top();
}
