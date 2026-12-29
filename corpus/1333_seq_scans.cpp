// std-trust: builtin
// The scans and std::adjacent_difference under std::execution::seq
// (STN-204, STN-77): the scans may write in place ("result may be equal to
// first") with a policy as without one; adjacent_difference with a policy
// requires the result not to overlap its input.
#include <array>
#include <execution>
#include <functional>
#include <numeric>
#include <vector>

// rules: STN-77
// expect: stone: assuming std::inclusive_scan
void running_total(std::vector<int>& values) {
  std::inclusive_scan(std::execution::seq, values.begin(), values.end(), values.begin());
}

// rules: STN-77
// expect: stone: assuming std::exclusive_scan
void offsets(std::vector<int>& sizes) {
  std::exclusive_scan(std::execution::seq, sizes.begin(), sizes.end(), sizes.begin(), 0);
}

// rules: STN-77
// expect: stone: assuming std::transform_inclusive_scan
void squared_total(std::vector<long>& values) {
  std::transform_inclusive_scan(std::execution::seq, values.begin(), values.end(), values.begin(),
                                [](long a, long b) { return a + b; }, [](long x) { return x * x; });
}

// rules: STN-77
// expect: stone: assuming std::adjacent_difference
void deltas(const std::vector<int>& readings, std::vector<int>& steps) {
  steps.resize(readings.size());
  std::adjacent_difference(std::execution::seq, readings.begin(), readings.end(), steps.begin());
}

// Without a policy the in-place form is allowed ([adjacent.difference]).
// rules: STN-77
// expect: stone: assuming std::adjacent_difference
void deltas_in_place(std::vector<int>& readings) {
  std::adjacent_difference(readings.begin(), readings.end(), readings.begin());
}

// --- Rejected ---

// With a policy the ranges shall not overlap.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 2 and 4 of 'std::adjacent_difference' may point into the same object
void deltas_in_place_seq(std::vector<int>& readings) {
  std::adjacent_difference(std::execution::seq, readings.begin(), readings.end(), readings.begin());
}

// Shifted by one: only the exact position is allowed.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 2 and 4 of 'std::inclusive_scan' may point into the same object
void shifted_total(std::vector<int>& values) {
  if (values.size() > 1)
    std::inclusive_scan(std::execution::seq, values.begin(), values.end() - 1, values.begin() + 1);
}

// rules: STN-204
// expect: not-stone: calls std::inclusive_scan with an execution policy other than std::execution::seq
void parallel_total(std::vector<int>& values) {
  std::inclusive_scan(std::execution::par, values.begin(), values.end(), values.begin());
}

// The transformed scans write one result per input: a destination as long
// as the input fits, a shorter one is past the array (STN-191).
// rules: STN-191
// expect: stone
int negated(int x) { return -x; }

// rules: STN-191
// expect: stone: assuming std::array::begin
int negated_prefix() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 4> out{};
  std::transform_exclusive_scan(std::execution::seq, in.begin(), in.end(), out.begin(), 0, std::plus<int>{},
                                negated);
  return out[3];
}

// rules: STN-191
// expect: not-stone: calls std::transform_inclusive_scan so that it may reach 4 positions from 'out.begin()', which has 2 elements from it on in its array of 2: past the array
int negated_running_short() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 2> out{};
  std::transform_inclusive_scan(std::execution::seq, in.begin(), in.end(), out.begin(), std::plus<int>{}, negated);
  return out[1];
}

// rules: STN-191
// expect: not-stone: calls std::transform_exclusive_scan so that it may reach 4 positions from 'out.begin() + 1', which has 3 elements from it on in its array of 4: past the array
int negated_prefix_offset() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 4> out{};
  std::transform_exclusive_scan(std::execution::seq, in.begin(), in.end(), out.begin() + 1, 0, std::plus<int>{},
                                negated);
  return out[3];
}
