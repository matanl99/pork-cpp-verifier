// pork-args: --silver
// std: c++26
// std-trust: builtin

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <deque>
#include <inplace_vector>
#include <queue>
#include <span>
#include <string>
#include <vector>

// rules: SLV-183, SLV-147
// expect: silver: type std::span
int clipped(std::span<const char> in) {
  std::inplace_vector<char, 16> b;
  b.append_range(in.first(std::min<std::size_t>(in.size(), 16)));
  return static_cast<int>(b.size());
}

// rules: SLV-183
// expect: silver: type std::span
void slices() {
  std::array<int, 3> a{1, 2, 3};
  std::vector<int> v{7};
  // The count uses the old size, before assign_range clears v.
  v.assign_range(std::span(a).last(v.size()));
  assert(v.size() == 1 && v.front() == 3);
  v.insert_range(v.begin(), std::span(a).subspan(1, 1));
  assert(v.front() == 2 && v.size() == 2);
}

// rules: SLV-183
// expect: silver: type std::span
void adapters() {
  std::vector<int> a{1, 2, 3};
  std::deque<int> d{7};
  d.prepend_range(std::span(a).last(2));
  std::priority_queue<int> p;
  p.push_range(std::span(a).first(2));
  assert(d.front() == 2 && p.top() == 2);
}

// rules: SLV-183
// expect: silver: type std::span
void strings(std::span<const char> s) {
  std::string t;
  if (!s.empty()) {
    t.append_range(s.first(1));
    t.assign_range(s.last(1));
    assert(t.size() == 1 && t.front() == s.back());
  }
}

// rules: SLV-183
// expect: stone: not silver: precondition of 'std::span::first': count <= size()
void short_input(std::span<const int> in) {
  std::vector<int> v;
  v.append_range(in.first(1));
}

// rules: SLV-183, SLV-147
// expect: stone: not silver: std::inplace_vector::append_range throws std::bad_alloc: more than capacity() elements
void too_many() {
  std::array<int, 2> a{1, 2};
  std::inplace_vector<int, 1> v;
  v.append_range(std::span(a).first(2));
}

// rules: STN-137
// expect: not-stone: may be the same object and one is changed
void overlap() {
  std::vector<int> v{1, 2};
  v.append_range(std::span(v).first(1));
}

// rules: SLV-183
// expect: silver: type std::span
void chained() {
  std::array<int, 3> a{1, 2, 3};
  std::queue<int> q;
  q.push_range(std::span(a).subspan(1).first<1>());
  assert(q.size() == 1 && q.front() == 2);
}

// rules: SLV-183
// expect: stone: not silver: cannot translate to C: std::vector::append_range of a temporary (name the range in a local first)
void other_temporary(std::span<const int> s) {
  std::vector<int> v;
  v.append_range(std::span<const int>(s));
}

// rules: SLV-183
// expect: silver: type std::span
void named_string_range() {
  std::array<char, 2> a{'x', 'y'};
  std::span<const char> part(a);
  std::string t = "a";
  t.append_range(part);
  assert(t == "axy");
  std::string u = "abc";
  u.assign_range(part);
  assert(u == "xy");
}

// rules: SLV-183
// expect: silver: type std::span
void fixed_prefix() {
  std::vector<int> src{4, 5, 6};
  std::vector<int> dst;
  dst.append_range(std::span(src).first<2>());
  assert(dst.size() == 2 && dst.front() == 4 && dst.back() == 5);
}

// rules: STN-93, SLV-183
// expect: silver: type std::span
// loans: ok
void repeat_append() {
  std::array<char, 2> a{'x', 'y'};
  std::span<const char> part(a);
  std::string t;
  t.append_range(part);
  t.append_range(part);
  assert(t == "xyxy");
}

// rules: STN-93, SLV-183
// expect: silver: type std::span
// loans: ok
void append_after_assign() {
  std::array<char, 2> a{'x', 'y'};
  std::span<char> part(a);
  std::string t = "abc";
  t.assign_range(part);
  t.append_range(part);
  assert(t == "xyxy");
}

// rules: STN-93, STN-137
// expect: not-stone: may be the same object and one is changed
// loans: rejected: may be the same object and one is changed
void overlapping_string() {
  std::string t = "abc";
  std::span<const char> part(t);
  t.append_range(part);
}

// rules: STN-93
// expect: not-stone: changes 't' while 'old' borrows 't[*]' and is used later
// loans: rejected: changes
char invalidated_span() {
  std::string t = "abc";
  std::span<const char> old(t);
  std::array<char, 2> a{'x', 'y'};
  std::span<const char> part(a);
  t.assign_range(part);
  return old[0];
}
