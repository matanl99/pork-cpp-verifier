// std-trust: builtin
#include <algorithm>
#include <span>
#include <vector>

// STN-87: positionIn(i,j) in summaries/std.txt says argument j is a
// position in the range argument i (rotate's and partial_sort's middle,
// nth_element's nth, [algorithms.requirements]). An iterator not known to
// point into that range is undefined behaviour and is rejected; one into
// it, also into what a std::span argument holds, stays allowed.

// rules: STN-87
// expect: stone: assuming
int rotate_own_middle(std::vector<int>& v) {
  std::ranges::rotate(v, v.begin() + 1);
  return 0;
}

// rules: STN-87
// expect: not-stone: loans: the position argument of 'std::ranges::rotate' is 'w[*]', which is not known to point into its range 'v'
int rotate_other_middle(std::vector<int>& v, std::vector<int>& w) {
  std::ranges::rotate(v, w.begin());
  return 0;
}

// rules: STN-87
// expect: not-stone: loans: the position argument of 'std::ranges::nth_element' is 'w[*]'
int nth_other(std::vector<int>& v, std::vector<int>& w) {
  std::ranges::nth_element(v, w.begin());
  return 0;
}

// rules: STN-87
// expect: stone: assuming
int partial_sort_own(std::vector<int>& v) {
  std::ranges::partial_sort(v, v.begin() + 1);
  return 0;
}

// rules: STN-87
// expect: not-stone: loans: the position argument of 'std::ranges::partial_sort' is 'w[*]'
int partial_sort_other(std::vector<int>& v, std::vector<int>& w) {
  std::ranges::partial_sort(v, w.begin());
  return 0;
}

// rules: STN-87
// expect: stone: assuming
int rotate_span(std::vector<int>& v) {
  std::span<int> s(v);
  std::ranges::rotate(s, s.begin() + 1);
  return 0;
}

// rules: STN-87
// expect: not-stone: loans: the position argument of 'std::ranges::rotate' is 'w[*]', which is not known to point into its range 'v[*]'
int rotate_span_other(std::vector<int>& v, std::vector<int>& w) {
  std::span<int> s(v);
  std::span<int> t(w);
  std::ranges::rotate(s, t.begin());
  return 0;
}

struct Two {
  std::vector<int> a;
  std::vector<int> b;
};

// rules: STN-87
// expect: stone: assuming
int rotate_field(Two& s) {
  std::ranges::rotate(s.a, s.a.begin());
  return 0;
}

// rules: STN-87
// expect: not-stone: loans: the position argument of 'std::ranges::rotate' is 's.b[*]', which is not known to point into its range 's.a'
int rotate_other_field(Two& s) {
  std::ranges::rotate(s.a, s.b.begin());
  return 0;
}

// The rows of m are one place for the loan model: m[1] is not told from m[0].
// rules: STN-87
// expect: not-stone: loans: the position argument of 'std::ranges::rotate' is 'm[*][*]'
int rotate_other_row(std::vector<std::vector<int>>& m) {
  std::ranges::rotate(m[0], m[1].begin());
  return 0;
}
