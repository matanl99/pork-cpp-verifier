// pork-args: --silver
// std-trust: builtin
//
// A reverse iterator is its base iterator: rbegin() is end(), *r the
// element before the base, ++r moves the base back.

#include <algorithm>
#include <cassert>
#include <deque>
#include <list>
#include <map>
#include <set>
#include <vector>

// rules: SLV-181
// expect: silver: assuming
int last_to_first(int x) {
  std::vector<int> v{1, 2, x};
  auto r = v.rbegin();
  assert(*r == x);
  ++r;
  assert(*r == 2);
  r++;
  assert(*r == 1);
  ++r;
  assert(r == v.rend());
  return 0;
}

// rules: SLV-181
// expect: stone: not silver (error): assertion
int rbegin_is_not_the_first() {
  std::vector<int> v{1, 2, 3};
  assert(*v.rbegin() == 1);
  return 0;
}

// rules: SLV-181
// expect: stone: not silver (error): precondition of 'std::reverse_iterator::operator*': it != rend()
int past_rend() {
  std::vector<int> v{1};
  auto r = v.rbegin();
  ++r;
  return *r;
}

// rules: SLV-181
// expect: silver: assuming
int empty_and_other_sequences() {
  std::vector<int> v;
  std::deque<int> d{1, 2};
  std::list<int> l{3, 4};
  assert(v.rbegin() == v.rend() && *d.rbegin() == 2 && *l.crbegin() == 4);
  return 0;
}

// rules: SLV-181
// expect: silver: assuming
int ordered_containers() {
  std::map<int, int> m{{3, 30}, {1, 10}, {2, 20}};
  auto r = m.rbegin();
  assert(r->first == 3);
  ++r;
  assert(r->second == 20);
  --r;
  assert(r->first == 3);
  std::set<int> s{5, 1, 9};
  auto q = s.crbegin();
  ++q;
  ++q;
  assert(*q == 1);
  ++q;
  assert(q == s.crend());
  std::set<int> e;
  assert(e.rbegin() == e.rend());
  return 0;
}

// rules: SLV-181
// expect: stone: not silver (not supported yet): Silver does not handle reverse iterator expression
int in_an_algorithm() {
  std::vector<int> v{1, 2, 3};
  auto r = std::find(v.rbegin(), v.rend(), 2);
  return r == v.rend() ? 0 : 1;
}
