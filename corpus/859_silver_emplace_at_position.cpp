// pork-args: --silver
// std-trust: builtin
//
// emplace(pos, ...) and emplace_after(pos, ...) on sequence containers
// insert one element at the position, as insert(pos, x) does.

#include <cassert>
#include <deque>
#include <forward_list>
#include <list>
#include <string>
#include <vector>

// rules: SLV-178
// expect: silver: assuming
int in_the_middle(int x) {
  std::vector<int> v{1, 2, 3};
  auto it = v.emplace(v.begin() + 1, x);
  assert(v.size() == 4 && v[0] == 1 && v[1] == x && v[2] == 2 && v[3] == 3 && *it == x);
  return v[1];
}

// rules: SLV-178
// expect: stone: not silver (error): assertion
int in_the_middle_wrong(int x) {
  std::vector<int> v{1, 2, 3};
  v.emplace(v.begin() + 1, x);
  assert(v[1] == 2);
  return v[1];
}

// rules: SLV-178
// expect: silver: assuming
int deque_at_end() {
  std::deque<int> d{1};
  d.emplace(d.end(), 5);
  assert(d.back() == 5 && d.size() == 2);
  return d.back();
}

// rules: SLV-178
// expect: silver: assuming
long value_initialized_and_converted(int x) {
  std::vector<long> v{9};
  v.emplace(v.begin());
  v.emplace(v.end(), x);
  assert(v[0] == 0 && v[1] == 9 && v[2] == x);
  return v[2];
}

// rules: SLV-178
// expect: silver: assuming
int list_and_forward_list() {
  std::list<int> l{2};
  l.emplace(l.begin(), 1);
  std::forward_list<int> f{1, 3};
  f.emplace_after(f.begin(), 2);
  f.pop_front();
  assert(l.front() == 1 && l.size() == 2 && f.front() == 2);
  return f.front();
}

// rules: SLV-178
// expect: stone: not silver (model limit): std::vector may grow beyond
int grows_past_the_model(int n) {
  std::vector<int> v;
  for (int i = 0; i < n && i < 100; ++i) v.emplace(v.begin(), i);
  return v.empty() ? 0 : v[0];
}

// rules: SLV-178
// expect: stone: not silver (not supported yet): Silver does not handle std::vector::emplace with more than one argument
int two_arguments() {
  std::vector<std::string> v;
  v.emplace(v.begin(), 2, 'a');
  return static_cast<int>(v.size());
}
