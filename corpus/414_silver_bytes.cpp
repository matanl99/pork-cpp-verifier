// pork-args: --silver
// std-trust: builtin
//
// SLV-101: memset, memcpy, memmove och std::bit_cast i C (STN-17, STN-39).
// Fallen räknar med de exakta bytena: en division med noll ska hittas när
// bytena ger 0 och inte annars, så en översättning som tappar värdet syns.
#include <bit>
#include <cstring>

struct P { int x; int y; };
struct Q { P p; int z[2]; };

// rules: SLV-101
// expect: stone: not silver: division by zero
int memset_zero_divides() {
  P p;
  std::memset(&p, 0, sizeof p);
  return 10 / p.y;
}
// 0x07070707 är inte 0.
// rules: SLV-101
// expect: silver: assuming std::memset
int memset_sevens() {
  P p;
  std::memset(&p, 7, sizeof p);
  return 10 / (p.y - 0x07070706);
}
// rules: SLV-101
// expect: stone: not silver: division by zero
int memset_sevens_exact() {
  P p;
  std::memset(&p, 7, sizeof p);
  return 10 / (p.y - 0x07070707);
}
// rules: SLV-101
// expect: stone: not silver: division by zero
int memset_array_last() {
  int a[3];
  std::memset(a, 0, sizeof a);
  return 10 / a[2];
}
// rules: SLV-101
// expect: silver: assuming std::memcpy
int memcpy_copies(const P& b) {
  P a;
  std::memcpy(&a, &b, sizeof a);
  return a.y == b.y ? 1 : 10 / (a.y - b.y);
}
// rules: SLV-101
// expect: stone: not silver: division by zero
int memcpy_nested_zero() {
  Q b{{1, 2}, {3, 0}};
  Q a;
  std::memcpy(&a, &b, sizeof a);
  return 10 / a.z[1];
}
// rules: SLV-101
// expect: silver: assuming std::memcpy
int memcpy_nested_value() {
  Q b{{1, 2}, {3, 4}};
  Q a;
  std::memcpy(&a, &b, sizeof a);
  return 10 / (a.z[1] - 3);
}
// rules: SLV-101
// expect: stone: not silver: division by zero
int memcpy_literal() {
  char buf[4];
  std::memcpy(buf, "abc", sizeof buf);
  return 10 / buf[3];
}
// rules: SLV-101
// expect: stone: not silver: division by zero
int memmove_overlap() {
  int a[2] = {0, 5};
  std::memmove(a, a, sizeof a);
  return 10 / a[0];
}
// 1.0f har bitarna 0x3f800000 (iec559).
// rules: SLV-101
// expect: stone: not silver: division by zero
unsigned memcpy_float_bits() {
  float f = 1.0f;
  unsigned u;
  std::memcpy(&u, &f, sizeof u);
  return 10u / (u - 0x3f800000u);
}
// rules: SLV-101
// expect: silver: assuming iec559 float, std::memcpy
unsigned memcpy_float_bits_other() {
  float f = 1.0f;
  unsigned u;
  std::memcpy(&u, &f, sizeof u);
  return 10u / (u - 0x3f800001u);
}
// rules: SLV-101
// expect: stone: not silver: division by zero
unsigned bit_cast_exact() { return 10u / (std::bit_cast<unsigned>(1.0f) - 0x3f800000u); }
// rules: SLV-101
// expect: silver: assuming iec559 float, std::bit_cast
unsigned bit_cast_other() { return 10u / (std::bit_cast<unsigned>(1.0f) - 0x3f800001u); }
// rules: SLV-101
// expect: stone: not silver: division by zero
int bit_cast_back(unsigned u) {
  float f = std::bit_cast<float>(u);
  return f == 1.0f ? 10 / static_cast<int>(u - 0x3f800000u) : 0;
}

// ---- SLV-11 för omtolkade bitar: bool och enum utan fast typ
// rules: SLV-11, SLV-101
// expect: stone: not silver: reinterpreted bits that are not a bool
bool bit_cast_bool_any(unsigned char c) { return std::bit_cast<bool>(c); }
// rules: SLV-11, SLV-101
// expect: silver: assuming std::bit_cast
bool bit_cast_bool_checked(unsigned char c) { return c <= 1 ? std::bit_cast<bool>(c) : false; }
// rules: SLV-11, SLV-101
// expect: silver: assuming std::memcpy
bool memcpy_bools() {
  unsigned char s[2] = {0, 1};
  bool b[2];
  std::memcpy(b, s, sizeof b);
  return b[1];
}
// rules: SLV-11, SLV-101
// expect: stone: not silver: reinterpreted bits that are not a bool
bool memcpy_bools_bad() {
  unsigned char s[2] = {0, 2};
  bool b[2];
  std::memcpy(b, s, sizeof b);
  return b[0];
}
enum Plain { plain_a, plain_b };
// rules: SLV-11, SLV-101
// expect: stone: not silver: conversion to enum out of range
Plain bit_cast_enum_any(unsigned u) { return std::bit_cast<Plain>(u); }
// rules: SLV-11, SLV-101
// expect: silver: assuming std::bit_cast
Plain bit_cast_enum_checked(unsigned u) { return u < 2 ? std::bit_cast<Plain>(u) : plain_a; }
enum class Fixed : unsigned { a, b };
// En enum med fast typ har ett värde för varje bitmönster i typen.
// rules: SLV-11, SLV-101
// expect: silver: assuming std::bit_cast
Fixed bit_cast_fixed(unsigned u) { return std::bit_cast<Fixed>(u); }

#include <cmath>
#include <cstdint>
#include <pork/annotations.hpp>

// A NaN is compared as integer bits, including its sign and payload.
// rules: SLV-101
// expect: silver: assuming iec559 double, std::bit_cast
std::uint64_t nan_bits() {
  PORK_POST(std::uint64_t r, r == 0xfff8000000000123ULL);
  return std::bit_cast<std::uint64_t>(std::bit_cast<double>(0xfff8000000000123ULL));
}

// rules: SLV-101
// expect: stone: not silver: postcondition of 'nan_bits_wrong'
std::uint64_t nan_bits_wrong() {
  PORK_POST(std::uint64_t r, r != 0xfff8000000000123ULL);
  return std::bit_cast<std::uint64_t>(std::bit_cast<double>(0xfff8000000000123ULL));
}

// rules: SLV-101
// expect: silver: assuming iec559 double, std::bit_cast, std::copysign
std::uint64_t nan_payload() {
  PORK_POST(std::uint64_t r, r == 0xfff8000000000123ULL);
  return std::bit_cast<std::uint64_t>(std::copysign(std::bit_cast<double>(0x7ff8000000000123ULL), -0.0));
}

// rules: SLV-101
// expect: silver: assuming iec559 float, std::bit_cast, std::signbit
bool negative_nan() {
  PORK_POST(bool r, r);
  return std::signbit(std::bit_cast<float>(0xffc00123U));
}
