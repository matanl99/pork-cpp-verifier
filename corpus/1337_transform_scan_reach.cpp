// std-trust: builtin
// STN-191: the transformed scans write one result per input
// ([transform.inclusive.scan], [transform.exclusive.scan]), so a
// destination whose length is in its type must hold the input.
#include <array>
#include <functional>
#include <numeric>

// rules: STN-191
// expect: stone
int doubled(int x) { return 2 * x; }

// rules: STN-191
// expect: stone: assuming std::array::begin
int doubled_running() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 4> out{};
  std::transform_inclusive_scan(in.begin(), in.end(), out.begin(), std::plus<int>{}, doubled);
  return out[3];
}

// In place: result equal to first.
// rules: STN-191
// expect: stone: assuming std::array::begin
int doubled_in_place() {
  std::array<int, 4> values{1, 2, 3, 4};
  std::transform_exclusive_scan(values.begin(), values.end(), values.begin(), 0, std::plus<int>{}, doubled);
  return values[3];
}

// --- Rejected ---

// rules: STN-191
// expect: not-stone: calls std::transform_inclusive_scan so that it may reach 4 positions from 'out.begin()', which has 3 elements from it on in its array of 3: past the array
int doubled_running_short() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 3> out{};
  std::transform_inclusive_scan(in.begin(), in.end(), out.begin(), std::plus<int>{}, doubled);
  return out[2];
}

// rules: STN-191
// expect: not-stone: calls std::transform_exclusive_scan so that it may reach 4 positions from 'out.begin() + 2', which has 2 elements from it on in its array of 4: past the array
int doubled_prefix_offset() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 4> out{};
  std::transform_exclusive_scan(in.begin(), in.end(), out.begin() + 2, 0, std::plus<int>{}, doubled);
  return out[3];
}
