// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>
#include <vector>

// STN-77, STN-87: [alg.partitions]. std::is_partitioned reads [first, last);
// std::partition_copy reads [first, last) and writes each element to one of
// two outputs. The std::ranges forms of partition, stable_partition,
// is_partitioned, partition_copy and partition_point are trusted as the
// std:: ones; ranges::partition and stable_partition return a subrange of
// the range, which borrows it.

// rules: STN-21
// expect: stone
bool is_even(const int& x) { return x % 2 == 0; }

// rules: STN-77
// expect: stone: assuming
bool evens_first() {
  std::vector<int> c{2, 4, 1, 3};
  return std::is_partitioned(c.begin(), c.end(), is_even);
}

// rules: STN-77
// expect: stone: assuming
bool split_by_parity() {
  std::vector<int> c{3, 2, 1, 4};
  std::vector<int> t;
  std::vector<int> f;
  std::partition_copy(c.begin(), c.end(), std::back_inserter(t), std::back_inserter(f), is_even);
  return t.size() == 2;
}

// rules: STN-87
// expect: stone: assuming
bool ranges_partition_range() {
  std::vector<int> c{3, 2, 1, 4};
  auto r = std::ranges::partition(c, is_even);
  return r.begin() == c.begin() + 2;
}

// rules: STN-77
// expect: stone: assuming
bool ranges_stable_partition_iterators() {
  std::vector<int> c{3, 2, 1, 4};
  auto r = std::ranges::stable_partition(c.begin(), c.end(), is_even);
  return r.begin() == c.begin() + 2;
}

// rules: STN-87
// expect: stone: assuming
bool ranges_is_partitioned_and_point() {
  std::vector<int> c{2, 4, 1, 3};
  auto p = std::ranges::partition_point(c, is_even);
  return std::ranges::is_partitioned(c, is_even) && p == c.begin() + 2;
}

// rules: STN-87
// expect: stone: assuming
bool ranges_partition_copy_range() {
  std::vector<int> c{3, 2, 1, 4};
  std::vector<int> t;
  std::vector<int> f;
  std::ranges::partition_copy(c, std::back_inserter(t), std::back_inserter(f), is_even);
  return f.size() == 2;
}

// The outputs may not overlap the input or each other.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 3 and 4 of 'std::partition_copy' may point into the same object ('t[*]')
bool same_output_twice() {
  std::vector<int> c{3, 2, 1, 4};
  std::vector<int> t(4);
  std::partition_copy(c.begin(), c.end(), t.begin(), t.begin(), is_even);
  return true;
}

// rules: STN-62
// expect: not-stone: loans: operands 'c' and 'c[*]' of the call to 'std::ranges::partition_copy' may be the same object and one is changed
bool output_into_input() {
  std::vector<int> c{3, 2, 1, 4};
  std::vector<int> f(4);
  std::ranges::partition_copy(c, c.begin(), f.begin(), is_even);
  return true;
}

// Each output may receive every element.
// rules: STN-191
// expect: not-stone: calls std::ranges::partition_copy so that it may reach 4 positions from 't.begin()'
int short_output() {
  std::array<int, 4> c{3, 2, 1, 4};
  std::array<int, 2> t{};
  std::array<int, 4> f{};
  std::ranges::partition_copy(c, t.begin(), f.begin(), is_even);
  return t[0];
}

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::ranges::partition' is 'c[*]' to 'd[*]'
bool range_from_two_vectors() {
  std::vector<int> c{3, 2};
  std::vector<int> d{1};
  auto r = std::ranges::partition(c.begin(), d.end(), is_even);
  return r.empty();
}

// rules: STN-62
// expect: not-stone: loans: changes 'c' while 'r' borrows 'c[*]'
int subrange_kept_across_push() {
  std::vector<int> c{3, 2, 1, 4};
  auto r = std::ranges::partition(c, is_even);
  c.push_back(5);
  return *r.begin();
}
