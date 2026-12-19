// pork-args: --silver
// std-trust: builtin
//
// append_range, prepend_range, assign_range and push_range with a whole
// container, std::array or span as the range.

#include <array>
#include <cassert>
#include <deque>
#include <list>
#include <queue>
#include <stack>
#include <vector>

// rules: SLV-183
// expect: silver: assuming
bool sequences() {
  std::vector<int> v{1, 2, 3};
  std::vector<int> src{7, 8};
  v.append_range(src);
  std::deque<int> d{1, 2};
  std::array<int, 2> a{5, 6};
  d.prepend_range(a);
  std::list<int> l{1, 2, 3};
  l.assign_range(src);
  const bool ok = v.size() == 5 && v.back() == 8 && d.front() == 5 && d.size() == 4 && l.size() == 2 &&
                  l.front() == 7;
  assert(ok);
  return ok;
}

// rules: SLV-183
// expect: silver: assuming
bool adaptors() {
  std::stack<int> s;
  s.push(1);
  std::queue<int> q;
  q.push(1);
  std::priority_queue<int> p;
  p.push(3);
  std::vector<int> a{4, 9};
  s.push_range(a);
  q.push_range(a);
  p.push_range(a);
  const bool ok = s.size() == 3 && s.top() == 9 && q.front() == 1 && q.back() == 9 && p.top() == 9;
  assert(ok);
  return ok;
}

// rules: SLV-183
// expect: stone: not silver: assertion 'ok'
bool prepend_order() {
  std::deque<int> d{1};
  std::vector<int> src{7, 8};
  d.prepend_range(src);
  const bool ok = d.front() == 8;
  assert(ok);
  return ok;
}
