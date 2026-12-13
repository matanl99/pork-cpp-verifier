// pork-args: --silver
//
// SLV-146: std::unique_ptr<T[]> owns an array of n elements. The model
// carries n: std::make_unique<T[]>(n) holds n value-initialized elements,
// buf[i] checks that buf holds an array and that i < n. An input
// std::unique_ptr<T[]> has any number of elements up to the bound, which a
// function cannot state in a precondition: buf[i] on it is a finding.

// std-trust: builtin
#include <cstddef>
#include <memory>
#include <utility>

#include <pork/annotations.hpp>

namespace c617 {

// rules: SLV-146
// expect: silver: assuming std::make_unique, std::unique_ptr::operator[], std::unique_ptr<T[]> size <= 16
int first(int n) {
  PORK_PRE(n >= 1 && n <= 16);
  auto buf = std::make_unique<int[]>(static_cast<std::size_t>(n));
  return buf[0];
}

// rules: SLV-146
// expect: stone: not silver: precondition of 'std::unique_ptr<T[]>::operator[]': index < number of elements
int one_past(int n) {
  PORK_PRE(n >= 1 && n <= 16);
  auto buf = std::make_unique<int[]>(static_cast<std::size_t>(n));
  return buf[n];
}

// rules: SLV-146
// expect: silver: assuming std::make_unique, std::unique_ptr::operator[], std::unique_ptr<T[]> size <= 16
int fill_and_sum(int n) {
  PORK_PRE(n >= 0 && n <= 16);
  const std::size_t m = static_cast<std::size_t>(n);
  auto buf = std::make_unique<int[]>(m);
  for (std::size_t i = 0; i < m; ++i) buf[i] = static_cast<int>(i);
  int s = 0;
  for (std::size_t i = 0; i < m; ++i) s += buf[i];
  return s;
}

// rules: SLV-146
// expect: stone: not silver: precondition of 'std::unique_ptr<T[]>::operator[]': index < number of elements
int read_empty_array() {
  auto buf = std::make_unique<int[]>(0);
  return buf[0];
}

// A move takes the elements along; the source gets an array of its own.
// rules: SLV-146
// expect: silver: assuming std::make_unique, std::unique_ptr::operator[], std::unique_ptr<T[]> size <= 16
int read_after_move() {
  auto a = std::make_unique<int[]>(4);
  auto b = std::move(a);
  a = std::make_unique<int[]>(2);
  return a[1] + b[3];
}

// rules: SLV-146
// expect: silver: assuming std::make_unique, std::unique_ptr::operator bool, std::unique_ptr::operator[], std::unique_ptr::reset, std::unique_ptr<T[]> size <= 16
int checked_after_reset() {
  auto a = std::make_unique<int[]>(4);
  a.reset();
  return a ? a[0] : -1;
}

// rules: SLV-146
// expect: stone: not silver: std::unique_ptr<T[]> may grow beyond 24 elements
int any_count(int n) {
  PORK_PRE(n >= 0);
  auto buf = std::make_unique<int[]>(static_cast<std::size_t>(n));
  return buf ? 1 : 0;
}

// rules: SLV-146
// expect: stone: not silver: precondition of 'std::unique_ptr<T[]>::operator[]': get() != nullptr
int from_caller(const std::unique_ptr<int[]>& buf) { return buf[0]; }

}  // namespace c617
