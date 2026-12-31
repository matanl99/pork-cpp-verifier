// pork-args: --silver
// std-trust: builtin
//
// a.swap(b) on two local containers of the same type exchanges their
// values; a saved element needs storage identity too.

#include <cassert>
#include <deque>
#include <forward_list>
#include <list>
#include <map>
#include <queue>
#include <set>
#include <unordered_map>
#include <vector>

// rules: SLV-177
// expect: silver: assuming
int vector_values(int x) {
  std::vector<int> v{1, x};
  std::vector<int> o{7};
  v.swap(o);
  assert(v.size() == 1 && v[0] == 7 && o[1] == x);
  return o[0];
}

// rules: SLV-177
// expect: stone: not silver (error): assertion
int vector_values_wrong(int x) {
  std::vector<int> v{1, x};
  std::vector<int> o{7};
  v.swap(o);
  assert(v.size() == 2);
  return o[0];
}

// rules: SLV-177
// expect: silver: assuming
int deque_into_empty() {
  std::deque<int> v{1};
  std::deque<int> o;
  o.swap(v);
  assert(v.empty() && o.front() == 1);
  return o.front();
}

// rules: SLV-177
// expect: silver: assuming
int lists(int x) {
  std::list<int> v{x};
  std::forward_list<int> f{2, 3};
  std::forward_list<int> g;
  std::list<int> o;
  v.swap(o);
  f.swap(g);
  assert(v.empty() && o.front() == x && g.front() == 2);
  return o.size() == 1 ? 0 : 1;
}

// rules: SLV-177
// expect: silver: assuming
int ordered_and_unordered() {
  std::map<int, int> m{{1, 10}};
  std::map<int, int> n;
  std::set<int> s{1, 2};
  std::set<int> t{5};
  std::unordered_map<int, int> u{{3, 4}};
  std::unordered_map<int, int> w;
  m.swap(n);
  s.swap(t);
  u.swap(w);
  assert(m.empty() && n.at(1) == 10 && s.contains(5) && !s.contains(1) && t.size() == 2 && w.at(3) == 4);
  return 0;
}

// rules: SLV-177
// expect: silver: assuming
int adaptors() {
  std::queue<int> q;
  q.push(1);
  std::queue<int> r;
  q.swap(r);
  std::priority_queue<int> p;
  p.push(3);
  p.push(9);
  std::priority_queue<int> e;
  e.swap(p);
  assert(q.empty() && r.front() == 1 && p.empty() && e.top() == 9);
  return r.front();
}

// rules: SLV-177
// expect: stone: not silver (not supported yet): Silver does not handle vector swap with a saved element
int iterator_after_swap() {
  std::vector<int> v{1};
  std::vector<int> o{2};
  auto it = v.begin();
  v.swap(o);
  return *it;
}
