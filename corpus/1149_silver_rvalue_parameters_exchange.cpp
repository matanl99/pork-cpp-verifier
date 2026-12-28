// pork-args: --silver
// std-trust: builtin
//
// SLV-76: a T&& parameter is a pointer in C, given the moved path or a
// temporary of the caller; std::exchange(obj, v) keeps obj's old value
// and stores v ([utility.exchange]).

#include <string>
#include <utility>
#include <vector>

// rules: SLV-76
// expect: silver: assuming std::vector size <= 16
int first_or_zero(std::vector<int>&& v) { return v.empty() ? 0 : v[0]; }

// rules: SLV-76
// expect: silver: assuming
int moved_in() {
  std::vector<int> v(3, 7);
  return first_or_zero(std::move(v));
}

// rules: SLV-76
// expect: silver: assuming
int temporary_in() { return first_or_zero(std::vector<int>(2, 5)); }

// rules: SLV-76
// expect: stone: not silver (error): precondition of 'std::vector::operator[]'
int first_unchecked(std::vector<int>&& v) { return v[0]; }

// rules: SLV-76
// expect: silver: assuming
int exchange_vector() {
  std::vector<int> x(8, 3);
  std::vector<int> old = std::exchange(x, std::vector<int>(2, 1));
  return old[7] + x[1];
}

// rules: SLV-76
// expect: stone: not silver (error): precondition of 'std::vector::operator[]'
int exchange_vector_past_new_size() {
  std::vector<int> x(8, 3);
  std::vector<int> old = std::exchange(x, std::vector<int>(2, 1));
  return old[0] + x[5];
}

// rules: SLV-76
// expect: silver: assuming
int exchange_string() {
  std::string s = "ab";
  std::string t = std::exchange(s, std::string("xyz"));
  return s[2] + t[1];
}

// rules: SLV-76
// expect: stone: not silver (error): division by zero
int exchange_scalar() {
  int n = 1;
  int old = std::exchange(n, 5);
  return 10 / (old * n - 5);
}
