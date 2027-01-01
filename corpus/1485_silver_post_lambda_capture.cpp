// pork-args: --silver --silver-timeout=30
//
// esbmc needs about 11 s for make_below and make_below_changed, past the
// default 10 s; cbmc proves them within it.
//
// SLV-18: a postcondition's lambda that captures a value parameter. In
// the postcondition the parameter is its value on entry; the lambda gets
// that value as its capture, and a caller uses the postcondition.
//
// std-trust: builtin

#include <pork/annotations.hpp>

#include <algorithm>
#include <array>

using Codes = std::array<int, 16>;

// rules: SLV-18
// expect: silver: assuming
Codes make_below(int seed, int n) {
  PORK_PRE(n > 0 && n <= 16);
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [n](int x) { return x >= 0 && x < n; }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % n + n + i) % n;
  return r;
}

// The parameter changes in the body; the postcondition still means the
// value on entry.
// rules: SLV-18
// expect: silver: assuming
Codes make_below_changed(int seed, int n) {
  PORK_PRE(n > 1 && n <= 16);
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [n](int x) { return x >= 0 && x < n; }));
  Codes r{};
  const int m = n;
  n = 1;
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % m + m + i) % m;
  r[0] = r[0] % n;
  return r;
}

// The parameter grows in the body: the elements are below its new value,
// not below its value on entry, so the postcondition does not hold.
// rules: SLV-18
// expect: stone: not silver (error): postcondition of 'make_below_grown'
Codes make_below_grown(int seed, int n) {
  PORK_PRE(n > 0 && n <= 8);
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [n](int x) { return x >= 0 && x < n; }));
  Codes r{};
  n = 16;
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % n + n + i) % n;
  return r;
}

// A capture by reference sees the same value on entry.
// rules: SLV-18
// expect: silver: assuming
Codes make_below_ref(int seed, int n) {
  PORK_PRE(n > 0 && n <= 16);
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [&n](int x) { return x >= 0 && x < n; }));
  Codes r{};
  r[0] = seed > 0 ? n - 1 : 0;
  return r;
}

// rules: SLV-18
// expect: silver: assuming
int lookup_ref(int seed, const std::array<int, 4>& table) {
  Codes c = make_below_ref(seed, 4);
  return table[static_cast<unsigned>(c[0])];
}

// A wrong bound by the parameter: a finding.
// rules: SLV-18
// expect: stone: not silver (error): postcondition of 'make_below_wrong'
Codes make_below_wrong(int seed, int n) {
  PORK_PRE(n > 0 && n <= 16);
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [n](int x) { return x >= 0 && x < n; }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  return r;
}

// rules: SLV-18
// expect: silver: assuming
int lookup16(int seed, const Codes& table) {
  Codes c = make_below(seed, 16);
  return table[static_cast<unsigned>(c[3])];
}

// rules: SLV-18
// expect: silver: assuming
int lookup8(int seed, const std::array<int, 8>& table) {
  Codes c = make_below(seed, 8);
  return table[static_cast<unsigned>(c[3])];
}

// The bound is 16, the table has 8 entries: a finding.
// rules: SLV-18
// expect: stone: not silver (error): precondition of 'std::array::operator[]': index < size()
int lookup8_too_far(int seed, const std::array<int, 8>& table) {
  Codes c = make_below(seed, 16);
  return table[static_cast<unsigned>(c[3])];
}
