// STN-191, STN-112: std::data(c) of a std::vector or a std::basic_string is
// c.data() ([iterator.range]): it reads c as the member does, also when c
// is not const, and its result is what c.data() gives: null for an empty
// vector unless c is known not to be empty, never null for a string
// ([vector.data], [string.accessors]). What is written through it belongs
// to the expression around it, and the loan of c[*] it gives follows c.

// std-trust: builtin

#include <iterator>
#include <string>
#include <vector>

// rules: STN-191
// expect: stone: assuming
int vector_next_to_size(std::vector<int>& v) {
  if (v.empty()) return 0;
  return static_cast<int>(v.size()) + *std::data(v);
}

// rules: STN-191
// expect: stone: assuming
int const_vector(const std::vector<int>& v) {
  if (v.empty()) return 0;
  return *std::data(v);
}

// rules: STN-191
// expect: stone: assuming
int write_through(std::vector<int>& v) {
  if (v.empty()) return 0;
  *std::data(v) = 1;
  return v[0];
}

// rules: STN-112
// expect: stone: assuming
int string_untested(std::string& s) {
  char* p = std::data(s);
  return *p;
}

// rules: STN-112
// expect: stone: assuming
int const_string(const std::string& s) { return *std::data(s); }

// An untested vector may be empty: its data() may be null.
// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int vector_untested(std::vector<int>& v) { return *std::data(v); }

// The pointer borrows v[*]: clearing v while it is used is rejected.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'p' borrows 'v[*]'
int cleared(std::vector<int>& v) {
  if (v.empty()) return 0;
  int* p = std::data(v);
  v.clear();
  return *p;
}

// A write through the result next to another read of v is still a side
// effect inside the expression.
// rules: STN-21
// expect: not-stone: side effect inside expression: =
int unsequenced(std::vector<int>& v) {
  if (v.empty()) return 0;
  return v[0] + (*std::data(v) = 2);
}
