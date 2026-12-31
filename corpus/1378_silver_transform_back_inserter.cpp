// pork-args: --silver
//
// SLV-230: std::transform, std::copy and std::move into
// std::back_inserter(v) push one element per input element; the callable
// is proved for each.

// std-trust: builtin
#include <algorithm>
#include <iterator>
#include <utility>
#include <vector>

// rules: SLV-230
// expect: stone: not silver (error): arithmetic overflow on signed *
std::vector<int> doubled(const std::vector<int>& v) {
  std::vector<int> r;
  std::transform(v.begin(), v.end(), std::back_inserter(r), [](int x) { return x * 2; });
  return r;
}

// rules: SLV-230
// expect: silver: std::vector size <= 16
std::vector<long> doubled_wide(const std::vector<int>& v) {
  std::vector<long> r;
  std::transform(v.begin(), v.end(), std::back_inserter(r), [](int x) { return static_cast<long>(x) * 2; });
  return r;
}

// rules: SLV-230
// expect: stone: not silver (error): division by zero
std::vector<int> inverses(const std::vector<int>& v) {
  std::vector<int> r;
  std::transform(v.begin(), v.end(), std::back_inserter(r), [](int x) { return 100 / x; });
  return r;
}

// Each element is appended once, after what was there.
// rules: SLV-230
// expect: silver: std::vector size <= 16
int appended(const std::vector<int>& v) {
  std::vector<int> r{7};
  std::transform(v.begin(), v.end(), std::back_inserter(r), [](int x) { return x & 1; });
  return 10 / (static_cast<int>(r.size() - v.size()) + r[0] - 7);
}

// rules: SLV-230
// expect: silver: std::vector size <= 16
std::vector<int> parity_pairs(const std::vector<int>& a, const std::vector<int>& b) {
  std::vector<int> r;
  if (b.size() < a.size()) return r;
  std::transform(a.begin(), a.end(), b.begin(), std::back_inserter(r), [](int x, int y) { return (x ^ y) & 1; });
  return r;
}

// std::copy keeps the values.
// rules: SLV-230
// expect: stone: not silver (error): division by zero
int copied_first(const std::vector<int>& v) {
  std::vector<int> r;
  std::copy(v.begin(), v.end(), std::back_inserter(r));
  if (v.empty()) return 0;
  return 10 / (r[0] - v[0]);
}

// rules: SLV-230
// expect: silver: std::vector size <= 16
std::vector<int> moved(std::vector<int> v) {
  std::vector<int> r;
  std::move(v.begin(), v.end(), std::back_inserter(r));
  return r;
}
