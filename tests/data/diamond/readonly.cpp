#include <array>
#include <cstddef>
#include <span>

using Array = std::array<int, 4>;
using Fixed = std::span<const int, 4>;
using Span = std::span<const int>;

int array_ref(const Array& a) {
  return (a[0] & 127) + (a[1] & 127) + (a[2] & 127) + (a[3] & 127);
}
PORK_EQUIVALENT(array_ref)
int array_loop(const Array& a) {
  int sum = 0;
  for (int x : a) sum += x & 127;
  return sum;
}
PORK_EQUIVALENT(array_ref)
int array_wrong(const Array& a) { return (a[0] & 127) + (a[1] & 127) + (a[2] & 127); }

int fixed_ref(Fixed a) {
  return (a[0] & 127) + (a[1] & 127) + (a[2] & 127) + (a[3] & 127);
}
PORK_EQUIVALENT(fixed_ref)
int fixed_loop(Fixed a) {
  int sum = 0;
  for (int x : a) sum += x & 127;
  return sum;
}
PORK_EQUIVALENT(fixed_ref)
int fixed_wrong(Fixed a) { return (a[0] & 127) + (a[1] & 127) + (a[2] & 127); }

int first(Span v) { return v.empty() ? 0 : v[0]; }
PORK_EQUIVALENT(first)
int head(Span v) { return v.size() == 0 ? 0 : v.front(); }
PORK_EQUIVALENT(first)
int last(Span v) { return v.empty() ? 0 : v.back(); }
PORK_EQUIVALENT(first)
int nonempty(Span v) {
  PORK_PRE(!v.empty());
  return v.front();
}

int indexed(Span v) {
  PORK_PRE(v.size() <= 4);
  int sum = 0;
  for (std::size_t i = 0; i < v.size(); ++i) sum += v[i] & 127;
  return sum;
}
PORK_EQUIVALENT(indexed)
int ranged(Span v) {
  PORK_PRE(v.size() <= 4);
  int sum = 0;
  for (int x : v) sum += x & 127;
  return sum;
}

int mutable_ref(std::span<int> v) { return v.empty() ? 0 : v[0]; }
PORK_EQUIVALENT(mutable_ref)
int mutable_impl(std::span<int> v) { return v.empty() ? 0 : v[0]; }

PORK_EQUIVALENT(first)
int limited_only_here(Span v) {
  PORK_PRE(v.size() <= 4);
  return v.empty() ? 0 : v.front();
}

PORK_EQUIVALENT(fixed_ref)
int wrong_extent(std::span<const int, 3> v) { return v[0]; }

int writable_ref(Array& a) { return a[0]; }
PORK_EQUIVALENT(writable_ref)
int writable_impl(Array& a) { return a[0]; }

PORK_EQUIVALENT(array_ref)
int array_gap(const Array& a) {
  PORK_PRE(a[1] != 42);
  return 0;
}
PORK_EQUIVALENT(fixed_ref)
int fixed_gap(Fixed v) {
  PORK_PRE(v[1] != 42);
  return 0;
}
PORK_EQUIVALENT(first)
int span_gap(Span v) {
  PORK_PRE(v.size() < 2 || v[1] != 42);
  return 0;
}
