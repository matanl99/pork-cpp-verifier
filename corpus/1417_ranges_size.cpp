// pork-args: --silver
// std-trust: builtin
//
// [range.prim.size] and [range.prim.ssize] query the same length.
// A call through the standard object still reaches user code (STN-67).

#include <cstddef>
#include <ranges>
#include <vector>

// rules: SLV-24
// expect: silver: assuming
int first(const std::vector<int>& v) {
  if (std::ranges::size(v) == 0) return 0;
  return v.front();
}

// rules: SLV-24
// expect: silver: assuming
int last(const std::vector<int>& v) {
  const auto n = std::ranges::ssize(v);
  if (n <= 0) return 0;
  return v[n - 1];
}

// rules: SLV-24
// expect: stone: not silver (error): precondition of 'std::vector::operator[]': index < size()
int one_past(const std::vector<int>& v) { return v[std::ranges::size(v)]; }

struct Custom {
  std::size_t size() const;
  const int* begin() const;
  const int* end() const;
  const int* data() const;
};

// rules: STN-67
// expect: not-stone: calls 'Custom::size' with no definition
std::size_t query(const Custom& r) { return std::ranges::size(r); }

// rules: STN-67
// expect: not-stone: calls 'Custom::size' with no definition
long signed_query(const Custom& r) { return std::ranges::ssize(r); }

// rules: STN-191
// expect: not-stone: calls 'std::ranges::
bool custom_data(const Custom& r) { return std::ranges::data(r) != nullptr; }

// rules: STN-191
// expect: not-stone: calls 'std::ranges::
bool custom_cdata(const Custom& r) { return std::ranges::cdata(r) != nullptr; }

// The const-vector entry must not grant access through a mutable vector.
// rules: STN-191
// expect: not-stone: calls 'std::ranges::
bool mutable_data(std::vector<int>& v) { return std::ranges::data(v) != nullptr; }
