// pork-args: --silver
//
// Contracts about the contents of an array or a vector (SLV-17, SLV-18):
// std::all_of, std::any_of and std::none_of in PORK_PRE and PORK_POST say
// something of every element, and a function or its caller uses that to
// prove an index. A precondition is checked at every call, a postcondition
// is proved at every return, and a wrong one is a finding.
//
// std-trust: builtin

#include <pork/annotations.hpp>

#include <algorithm>
#include <array>
#include <vector>

using Codes = std::array<int, 16>;

// rules: SLV-17
// expect: silver
static bool in_table(int x) { return x >= 0 && x < 16; }

// rules: SLV-17
// expect: silver: assuming
int sum_lookup(const Codes& a, const Codes& table) {
  PORK_PRE(std::all_of(a.begin(), a.end(), [](int x) { return x >= 0 && x < 16; }));
  int s = 0;
  for (int i = 0; i < 16; ++i) s = table[static_cast<unsigned>(a[i])] % 1000 + s % 1000;
  return s;
}

// rules: SLV-17
// expect: silver: assuming
int sum_lookup_named(const Codes& a, const Codes& table) {
  PORK_PRE(std::all_of(a.begin(), a.end(), in_table));
  int s = 0;
  for (int i = 0; i < 16; ++i) s = table[static_cast<unsigned>(a[i])] % 1000 + s % 1000;
  return s;
}

// The same body without the precondition.
// rules: SLV-17
// expect: stone: not silver (error): precondition of 'std::array::operator[]': index < size()
int sum_lookup_bare(const Codes& a, const Codes& table) {
  int s = 0;
  for (int i = 0; i < 16; ++i) s = table[static_cast<unsigned>(a[i])] % 1000 + s % 1000;
  return s;
}

// rules: SLV-17
// expect: silver: assuming
int sum_bounded(const Codes& a) {
  PORK_PRE(std::none_of(a.begin(), a.end(), [](int x) { return x < -1000 || x > 1000; }));
  int s = 0;
  for (int i = 0; i < 16; ++i) s += a[static_cast<unsigned>(i)];
  return s;
}

// rules: SLV-17
// expect: silver: assuming
int first_in_table(const Codes& a, const Codes& table) {
  PORK_PRE(std::ranges::all_of(a, in_table));
  return table[static_cast<unsigned>(a[2])];
}

// rules: SLV-17
// expect: silver: assuming
int vector_lookup(const std::vector<int>& v, const Codes& table) {
  PORK_PRE(v.size() <= 8);
  PORK_PRE(std::all_of(v.begin(), v.end(), in_table));
  int s = 0;
  for (int x : v) s = s % 1000 + table[static_cast<unsigned>(x)] % 1000;
  return s;
}

// A caller with a local array whose elements are all in range.
// rules: SLV-17
// expect: silver: assuming
int call_with_local(const Codes& table) {
  Codes c{};
  for (int i = 0; i < 16; ++i) c[static_cast<unsigned>(i)] = 15 - i;
  return sum_lookup(c, table);
}

// rules: SLV-17
// expect: stone: not silver (error): precondition of 'sum_lookup'
int call_with_bad_element(const Codes& table) {
  Codes c{};
  c[5] = 16;
  return sum_lookup(c, table);
}

// rules: SLV-17
// expect: stone: not silver (error): precondition of 'sum_lookup'
int call_with_input(const Codes& a, const Codes& table) { return sum_lookup(a, table); }

// rules: SLV-18
// expect: silver: assuming
Codes make_codes(int seed) {
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), in_table));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  return r;
}

// rules: SLV-18
// expect: silver: assuming
Codes make_codes_lambda(int seed) {
  PORK_POST(Codes r, std::all_of(r.cbegin(), r.cend(), [](int x) { return x >= 0 && x < 16; }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  return r;
}

// One element may be 16.
// rules: SLV-18
// expect: stone: not silver (error): postcondition of 'make_codes_wrong'
Codes make_codes_wrong(int seed) {
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), in_table));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  r[15] = seed == 7 ? 16 : 0;
  return r;
}

// The caller indexes with the result: the postcondition proves it.
// rules: SLV-18
// expect: silver: assuming
int lookup_code(int seed, const Codes& table) {
  Codes c = make_codes(seed);
  return table[static_cast<unsigned>(c[3])];
}

// rules: SLV-18
// expect: silver: assuming
void fill_in_table(std::vector<int>& v) {
  PORK_PRE(v.size() <= 8);
  PORK_UNCHANGED(v.size());
  PORK_POST(void, std::all_of(v.cbegin(), v.cend(), in_table));
  for (auto& x : v) x = 3;
}

// rules: SLV-18
// expect: silver: assuming
int lookup_filled(std::vector<int>& v, const Codes& table) {
  PORK_PRE(v.size() <= 8 && !v.empty());
  fill_in_table(v);
  return table[static_cast<unsigned>(v[0])];
}
