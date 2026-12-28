// std-trust: builtin
//
// STN-4, STN-62: the copying forms of [alg.modifying.operations] and the
// std::ranges forms of the copying, moving and shifting algorithms are
// trusted, with roles for their iterator forms ([alg.remove], [alg.replace],
// [alg.reverse], [alg.rotate], [alg.random.sample], [alg.shift], [alg.move],
// [alg.swap]): the input is an interval in one object, an output shall not
// overlap it, and the std:: results are positions in the output (in the
// range for shift_left and shift_right).

#include <algorithm>
#include <random>
#include <vector>

// rules: STN-4, STN-62
// expect: stone: std::remove_copy
bool remove_copy_to_other() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  auto r = std::remove_copy(c.begin(), c.end(), o.begin(), 2);
  return r == o.begin() + 2;
}

// rules: STN-4, STN-62
// expect: stone: std::replace_copy_if
bool replace_copy_if_to_other() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  auto r = std::replace_copy_if(c.begin(), c.end(), o.begin(), [](int x) { return x == 2; }, 9);
  return r == o.end();
}

// rules: STN-4, STN-62
// expect: stone: std::reverse_copy
bool reverse_copy_to_other() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  auto r = std::reverse_copy(c.begin(), c.end(), o.begin());
  return r == o.end();
}

// rules: STN-4, STN-62
// expect: stone: std::rotate_copy
bool rotate_copy_to_other() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  auto r = std::rotate_copy(c.begin(), c.begin() + 2, c.end(), o.begin());
  return r == o.end();
}

// rules: STN-4, STN-62
// expect: stone: std::sample
bool sample_to_other() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::mt19937 g(1);
  auto r = std::sample(c.begin(), c.end(), o.begin(), 3, g);
  return r == o.begin() + 3;
}

// rules: STN-4, STN-62
// expect: stone: std::shift_left
bool shift_left_in_place() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  auto r = std::shift_left(c.begin(), c.end(), 2);
  return r == c.begin() + 3 && o[0] == 0;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::replace_copy
bool ranges_replace_copy_iterators() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::replace_copy(c.begin(), c.end(), o.begin(), 2, 9);
  return o[1] == 9;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::unique_copy
bool ranges_unique_copy_iterators() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::unique_copy(c.begin(), c.end(), o.begin());
  return o[1] == 2;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::move_backward
bool ranges_move_backward_iterators() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::move_backward(c.begin(), c.end(), o.end());
  return o[0] == 1;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::rotate_copy
bool ranges_rotate_copy_whole() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::rotate_copy(c, c.begin() + 2, o.begin());
  return o[0] == 2;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::swap_ranges
bool ranges_swap_ranges_whole() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::swap_ranges(c, o);
  return c[0] == 0;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::shuffle
bool ranges_shuffle_iterators() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::mt19937 g(1);
  std::ranges::shuffle(c.begin(), c.end(), g);
  return o[0] == 0;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::shift_right
bool ranges_shift_right_whole() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::shift_right(c, 3);
  return o[0] == 0;
}

// rules: STN-4, STN-62
// expect: stone: std::ranges::fill_n
bool ranges_copy_n_and_fill_n() {
  std::vector<int> c{1, 2, 2, 3, 2};
  std::vector<int> o(5);
  std::ranges::copy_n(c.begin(), 3, o.begin());
  std::ranges::fill_n(o.begin() + 3, 2, 7);
  return o[4] == 7;
}

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::remove_copy' may point into the same object ('c[*]')
bool remove_copy_into_input() {
  std::vector<int> c{1, 2, 2, 3, 2, 0};
  auto r = std::remove_copy(c.begin(), c.begin() + 5, c.begin() + 1, 2);
  return r == c.end();
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::rotate_copy' is 'c[*]' to 'd[*]'
bool rotate_copy_mixed_middle() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{4};
  std::vector<int> o(3);
  auto r = std::rotate_copy(c.begin(), d.begin(), c.end(), o.begin());
  return r == o.end();
}

// rules: STN-62
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::ranges::move' may point into the same object ('c[*]')
bool ranges_move_into_input() {
  std::vector<int> c{1, 2, 3, 0};
  std::ranges::move(c.begin(), c.begin() + 3, c.begin() + 1);
  return c[0] == 1;
}

// rules: STN-62
// expect: not-stone: loans: operands 'c' and 'c[*]' of the call to 'std::ranges::sample' may be the same object
bool ranges_sample_into_input() {
  std::vector<int> c{1, 2, 3, 0};
  std::mt19937 g(1);
  std::ranges::sample(c, c.begin() + 1, 2, g);
  return c[0] == 1;
}

// rules: STN-62
// expect: not-stone: loans: the range (first, last) of 'std::ranges::shift_right' is 'c[*]' to 'd[*]'
bool ranges_shift_mixed() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> d{4};
  std::ranges::shift_right(c.begin(), d.end(), 1);
  return c[0] == 1;
}

// rules: STN-62
// expect: not-stone: loans: changes 'o' while 'r' borrows 'o[*]' and is used later
bool reverse_copy_then_grow() {
  std::vector<int> c{1, 2, 3};
  std::vector<int> o(3);
  auto r = std::reverse_copy(c.begin(), c.end(), o.begin());
  o.push_back(1);
  return r == o.end();
}
