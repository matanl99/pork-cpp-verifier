// std-trust: builtin
#include <algorithm>
#include <vector>

// STN-62 (resultInEach), [algorithms.results]: the members of a std::ranges
// algorithm's in_out_result / in_in_out_result are positions in the range
// or the output they came from, in the order of the arguments: r.in in the
// input, r.out in the output. Each borrows only its own; std::mismatch's
// pair keeps its rule.

// rules: STN-62
// expect: stone: assuming
bool copy_out_at_output_end() {
  std::vector<int> c{1, 2, 2, 4};
  std::vector<int> o(4);
  auto r = std::ranges::copy(c, o.begin());
  return r.out == o.begin() + 4 && r.in == c.end();
}

// rules: STN-62
// expect: stone: assuming
bool set_union_members() {
  std::vector<int> c{1, 2, 2, 4};
  std::vector<int> d{2, 3, 4};
  std::vector<int> o(7);
  auto r = std::ranges::set_union(c, d, o.begin());
  return r.in1 == c.end() && r.in2 == d.end() && r.out == o.begin() + 5;
}

// rules: STN-62
// expect: stone: assuming
bool merge_iterator_form_members() {
  std::vector<int> c{1, 2};
  std::vector<int> d{3};
  std::vector<int> o(3);
  auto r = std::ranges::merge(c.begin(), c.end(), d.begin(), d.end(), o.begin());
  return r.in2 == d.end() && r.out == o.end();
}

// rules: STN-62
// expect: stone: assuming
bool copy_n_members() {
  std::vector<int> c{1, 2};
  std::vector<int> o(2);
  auto r = std::ranges::copy_n(c.begin(), 2, o.begin());
  return r.in == c.end() && r.out == o.end();
}

// r.out still borrows the output.
// rules: STN-62
// expect: not-stone: loans: changes 'o' while 'r' borrows 'o[*]'
int out_kept_across_push() {
  std::vector<int> c{1, 2};
  std::vector<int> o(2);
  auto r = std::ranges::copy(c, o.begin());
  o.push_back(9);
  return *(r.out - 1);
}

// r.in2 still borrows the second input.
// rules: STN-62
// expect: not-stone: loans: changes 'd' while 'r' borrows 'd[*]'
int in2_kept_across_push() {
  std::vector<int> c{1, 2};
  std::vector<int> d{3};
  std::vector<int> o(3);
  auto r = std::ranges::merge(c, d, o.begin());
  d.push_back(9);
  return *(r.in2 - 1);
}

// rules: STN-62
// expect: not-stone: loans: compares 'o[*]' with 'c[*]', which are not known to be the same object
bool out_against_input_end() {
  std::vector<int> c{1, 2};
  std::vector<int> o(2);
  auto r = std::ranges::copy(c, o.begin());
  return r.out == c.end();
}
