// pork-args: --silver
//
// SLV-18: a caller uses a postcondition whose std::all_of takes a lambda.
// The lambda is defined with the callee's body, which the caller does not
// have; the contract carries a copy of it. The copy for a postcondition
// assumes pork's checks, as the condition itself does at the call; a
// precondition's lambda keeps its checks, since the caller must meet it.
//
// std-trust: builtin

#include <pork/annotations.hpp>

#include <algorithm>
#include <array>

using Codes = std::array<int, 16>;

// rules: SLV-18
// expect: silver: assuming
Codes make_codes(int seed) {
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [](int x) { return x >= 0 && x < 16; }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  return r;
}

// rules: SLV-18
// expect: silver: assuming
int lookup_code(int seed, const Codes& table) {
  Codes c = make_codes(seed);
  return table[static_cast<unsigned>(c[3])];
}

// The postcondition says less than the caller needs: a finding.
// rules: SLV-18
// expect: silver: assuming
Codes make_small(int seed) {
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [](int x) { return x >= 0 && x < 32; }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  return r;
}

// rules: SLV-18
// expect: stone: not silver (error): precondition of 'std::array::operator[]': index < size()
int lookup_small(int seed, const Codes& table) {
  Codes c = make_small(seed);
  return table[static_cast<unsigned>(c[3])];
}

// A lambda that calls another lambda.
// rules: SLV-18
// expect: silver: assuming
Codes make_nested(int seed) {
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [](int x) {
              auto below = [](int y, int n) { return y < n; };
              return x >= 0 && below(x, 16);
            }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = (seed % 16 + 16 + i) % 16;
  return r;
}

// rules: SLV-18
// expect: silver: assuming
int lookup_nested(int seed, const Codes& table) {
  Codes c = make_nested(seed);
  return table[static_cast<unsigned>(c[3])];
}

// A precondition and a postcondition with lambdas: the precondition is
// still checked at the call.
// rules: SLV-17, SLV-18
// expect: silver: assuming
Codes shift_codes(const Codes& a) {
  PORK_PRE(std::all_of(a.begin(), a.end(), [](int x) { return x >= 0 && x < 15; }));
  PORK_POST(const Codes& r, std::all_of(r.begin(), r.end(), [](int x) { return x >= 1 && x < 16; }));
  Codes r{};
  for (int i = 0; i < 16; ++i) r[static_cast<unsigned>(i)] = a[static_cast<unsigned>(i)] + 1;
  return r;
}

// rules: SLV-17, SLV-18
// expect: silver: assuming
int shift_then_lookup(int seed, const Codes& table) {
  Codes c = make_codes(seed);
  c[0] = 0;
  for (int i = 0; i < 16; ++i) c[static_cast<unsigned>(i)] = c[static_cast<unsigned>(i)] % 15;
  return table[static_cast<unsigned>(shift_codes(c)[3])];
}

// rules: SLV-17
// expect: stone: not silver (error): precondition of 'shift_codes'
int shift_unchecked(int seed) {
  Codes c = make_codes(seed);
  return shift_codes(c)[0];
}
