// std-trust: builtin
//
// STN-62: std::mismatch gives a position in each range,
// {first1 + n, first2 + n}: r.first borrows the first range and r.second the
// second. Changing the second range while r.second is read later is a use
// after free, as changing the first is while r.first is read; each is
// compared with the end of its own range.
#include <algorithm>
#include <vector>

// rules: STN-62
// expect: not-stone: loans: changes 'd' while 'r' borrows 'd[*]'
int second_cleared() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin(), d.end());
  d.clear();
  d.shrink_to_fit();
  return r.second != d.end() ? *r.second : 0;
}

// rules: STN-62
// expect: not-stone: loans: changes 'd' while 'r' borrows 'd[*]'
int second_grown() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3, 5};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin());
  for (int k = 0; k < 100; ++k) d.push_back(k);
  return r.second != d.end() ? *r.second : 0;
}

// rules: STN-62
// expect: not-stone: loans: changes 'd' while 'r' borrows 'd[*]'
int ranges_second_cleared() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::ranges::mismatch(c, d);
  d.clear();
  d.shrink_to_fit();
  return r.in2 != d.end() ? *r.in2 : 0;
}

// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]'
int first_cleared() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin(), d.end());
  c.clear();
  return r.first != c.end() ? *r.first : 0;
}

// Nothing changes: both positions are read.
// rules: STN-62
// expect: stone: assuming
int both_read() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin(), d.end());
  return r.first != c.end() && r.second != d.end() ? *r.first + *r.second : 0;
}

// A change after the last use is fine.
// rules: STN-62
// expect: stone: assuming
int changed_after_use() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin(), d.end());
  const int k = r.second != d.end() ? *r.second : 0;
  d.clear();
  return k + (d.empty() ? 1 : 0);
}

// r.first borrows only c: changing d leaves it valid.
// rules: STN-62
// expect: stone: assuming
int first_kept_when_second_changes() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin(), d.end());
  d.clear();
  return (r.first != c.end() ? *r.first : 0) + (d.empty() ? 1 : 0);
}

// rules: STN-62
// expect: not-stone: loans: compares 'd[*]' with 'c[*]'
int second_against_the_wrong_end() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::mismatch(c.begin(), c.end(), d.begin(), d.end());
  return r.second != c.end() ? 1 : 0;
}

// The std::ranges forms: r.in1 borrows the first range, r.in2 the second.
// rules: STN-62
// expect: not-stone: loans: changes 'd' while 'r' borrows 'd[*]'
int ranges_iterators_second_cleared() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::ranges::mismatch(c.begin(), c.end(), d.begin(), d.end());
  d.clear();
  d.shrink_to_fit();
  return r.in2 != d.end() ? *r.in2 : 0;
}

// rules: STN-62
// expect: stone: assuming
int ranges_first_kept_when_second_changes() {
  std::vector<int> c{1, 2};
  std::vector<int> d{1, 3};
  const auto r = std::ranges::mismatch(c, d);
  d.clear();
  return (r.in1 != c.end() ? *r.in1 : 0) + (d.empty() ? 1 : 0);
}

// A member of the result read at once: in1 is a's position.
// rules: STN-62
// expect: stone: assuming
bool same_prefix_at_once(const std::vector<int>& a, const std::vector<int>& b) {
  return std::ranges::mismatch(a, b).in1 == a.end() && std::mismatch(a.begin(), a.end(), b.begin(), b.end()).second == b.end();
}

// rules: STN-62
// expect: not-stone: loans: compares 'b[*]' with 'a[*]'
bool second_at_once_against_the_wrong_end(const std::vector<int>& a, const std::vector<int>& b) {
  return std::ranges::mismatch(a, b).in2 == a.end();
}
