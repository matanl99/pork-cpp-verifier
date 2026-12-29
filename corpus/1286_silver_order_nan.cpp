// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false --no-warnings
// std-trust: builtin
#include <algorithm>
#include <functional>
#include <limits>
#include <vector>

// rules: SLV-210
// expect: stone: not silver (error): precondition of 'std::max_element': operator< is a strict weak ordering (no NaN)
double last_nan() {
  std::vector<double> v{2.0, -3.0, std::numeric_limits<double>::quiet_NaN()};
  return *std::max_element(v.begin(), v.end());
}

// The first element is not visited by the update loop.
// rules: SLV-210
// expect: stone: not silver (error): precondition of 'std::min_element': operator< is a strict weak ordering (no NaN)
float first_nan() {
  std::vector<float> v{std::numeric_limits<float>::quiet_NaN(), 2.0f};
  return *std::min_element(v.begin(), v.end(), std::greater<float>{});
}

// rules: SLV-210
// expect: stone: not silver (error): precondition of 'std::max_element'
bool one_nan() {
  std::vector<double> v{std::numeric_limits<double>::quiet_NaN()};
  return std::max_element(v.begin(), v.end(), std::less<>{}) == v.end();
}

// rules: SLV-210
// expect: silver: assuming
bool empty_interval() {
  std::vector<double> v{std::numeric_limits<double>::quiet_NaN()};
  return std::min_element(v.begin(), v.begin()) == v.begin();
}

// rules: SLV-210
// expect: silver: assuming
double outside_interval() {
  std::vector<double> v{std::numeric_limits<double>::quiet_NaN(), 4.0, 7.0};
  auto pos = v.begin();
  ++pos;
  return *std::max_element(pos, v.end());
}

// rules: SLV-167
// expect: stone: not silver (model limit): std::binary_search with NaN in search operands
bool nan_key() {
  std::vector<int> v{4, 8};
  return std::binary_search(v.begin(), v.end(), std::numeric_limits<double>::quiet_NaN());
}

// rules: SLV-209
// expect: stone: not silver (model limit): std::lower_bound with NaN in search operands
bool nan_in_range() {
  std::vector<double> v{std::numeric_limits<double>::quiet_NaN()};
  return std::lower_bound(v.begin(), v.end(), 4) == v.end();
}

// rules: SLV-209
// expect: stone: not silver (model limit): std::upper_bound with NaN in search operands
bool nan_upper_key() {
  std::vector<double> v{1.0, 3.0};
  return std::upper_bound(v.begin(), v.end(), std::numeric_limits<double>::quiet_NaN()) == v.end();
}

// rules: SLV-21
// expect: stone: not silver (error): precondition of 'std::max': no NaN
double scalar_nan() { return std::max(3.0, std::numeric_limits<double>::quiet_NaN()); }

// rules: SLV-21
// expect: stone: not silver (error): precondition of 'std::min': no NaN
double list_nan() { return std::min({3.0, std::numeric_limits<double>::quiet_NaN(), -2.0}); }

// rules: SLV-21
// expect: stone: not silver (error): precondition of 'std::clamp': no NaN
double clamp_nan() { return std::clamp(std::numeric_limits<double>::quiet_NaN(), 2.0, 3.0); }

// rules: SLV-208
// expect: stone: not silver (error): precondition of 'std::is_sorted'
bool sorted_nan() {
  std::vector<double> v{0.0, std::numeric_limits<double>::quiet_NaN()};
  return std::is_sorted(v.begin(), v.end());
}

// rules: SLV-206
// expect: stone: not silver (error): precondition of 'std::is_heap'
bool heap_nan() {
  std::vector<double> v{0.0, std::numeric_limits<double>::quiet_NaN()};
  return std::is_heap(v.begin(), v.end());
}

// rules: SLV-209
// expect: stone: not silver (error): precondition of 'std::lower_bound'
bool broken_partition() {
  std::vector<double> v{std::numeric_limits<double>::quiet_NaN(), 1.0};
  return std::lower_bound(v.begin(), v.end(), 2.0) == v.end();
}

// rules: SLV-167
// expect: silver: assuming
bool empty_search() {
  std::vector<int> v{1};
  return std::binary_search(v.begin(), v.begin(), std::numeric_limits<double>::quiet_NaN());
}
