// An iterator of a contiguous std container may be a field of the
// program's own class (STN-39): it borrows the elements, as a std::span
// field does.
// std-trust: builtin
#include <string>
#include <vector>

struct Range {
  std::vector<int>::const_iterator b, e;
};

// rules: STN-39
// expect: stone: assuming
int range_sum(const std::vector<int>& v) {
  Range r{v.begin(), v.end()};
  int s = 0;
  for (auto it = r.b; it != r.e; ++it) s += *it;
  return s;
}

// rules: STN-39
// expect: stone: assuming
Range whole(const std::vector<int>& v) { return Range{v.begin(), v.end()}; }

// rules: STN-39
// expect: stone: assuming
int count(const std::vector<int>& v) {
  Range r = whole(v);
  int n = 0;
  for (auto it = r.b; it != r.e; ++it) ++n;
  return n;
}

struct Chars {
  std::string::const_iterator b, e;
};

// rules: STN-39
// expect: stone: assuming
int length(const std::string& s) {
  Chars c{s.begin(), s.end()};
  return static_cast<int>(c.e - c.b);
}

// rules: STN-39
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int grows(std::vector<int>& v) {
  Range r = whole(v);
  v.push_back(1);
  return *r.b;
}

// rules: STN-39
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
int dangling() {
  Range r = whole(std::vector<int>{1, 2});
  return *r.b;
}

// rules: STN-39
// expect: not-stone: loans: compares 'v[*]' with 'w[*]', which are not known to be the same object
int mixed(const std::vector<int>& v, const std::vector<int>& w) {
  Range r{v.begin(), w.end()};
  return r.b == r.e ? 0 : 1;
}

// rules: STN-39
// expect: not-stone: loans: returns a loan of 'local[*]', which does not outlive the function
Range escape() {
  std::vector<int> local{1, 2};
  return whole(local);
}

// rules: STN-39
// expect: not-stone: return type std::vector<int>::const_iterator
std::vector<int>::const_iterator first(const std::vector<int>& v) { return v.begin(); }
