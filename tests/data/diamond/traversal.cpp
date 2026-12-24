#include <pork/annotations.hpp>
#include <span>
#include <stdexcept>

int first_term(const int* p, std::size_t n) {
  PORK_PRE(n <= 4);
  PORK_PRE(n == 0 || p != nullptr);
  return n ? *p % 100 : 0;
}

PORK_EQUIVALENT(first_term)
int scan(std::span<const int> v) {
  PORK_PRE(v.size() <= 4);
  int s = 0;
  for (int x : v) s += x % 100;
  return s;
}

PORK_EQUIVALENT(first_term)
int scan_index(std::span<const int> v) {
  PORK_PRE(v.size() <= 4);
  int s = 0;
  for (std::size_t i = 0; i < v.size(); ++i) s += v[i] % 100;
  return s;
}

int single(const int* p, std::size_t n) {
  PORK_PRE(n <= 1);
  PORK_PRE(n == 0 || p != nullptr);
  return n ? *p % 100 : 0;
}

PORK_EQUIVALENT(single)
int one_term(std::span<const int> v) {
  PORK_PRE(v.size() <= 1);
  int s = 0;
  for (int x : v) s += x % 100;
  return s;
}

PORK_EQUIVALENT(single)
int one_index(std::span<const int> v) {
  PORK_PRE(v.size() <= 1);
  int s = 0;
  for (std::size_t i = 0; i < v.size(); ++i) s += v[i] % 100;
  return s;
}

PORK_EQUIVALENT(single)
int blocked_loop(std::span<const int> v) {
  PORK_PRE(v.size() <= 1);
  if (v.size() > 1) throw std::invalid_argument("large");
  int s = 0;
  for (int x : v) s += x % 100;
  return s;
}

int zero_terms(const int* p, std::size_t n) {
  PORK_PRE(n == 0);
  return 0;
}

PORK_EQUIVALENT(zero_terms)
int scan_empty(std::span<const int> v) {
  PORK_PRE(v.size() <= 1);
  int s = 0;
  for (int x : v) s += x % 100;
  return s;
}

int many_terms(const int* p, std::size_t n) {
  PORK_PRE(n <= 32);
  PORK_PRE(p != nullptr);
  return 0;
}

PORK_EQUIVALENT(many_terms)
int scan_large(std::span<const int> v) {
  PORK_PRE(v.size() <= 32);
  int s = 0;
  for (int x : v) s += x % 100;
  return s;
}

// A range-for initializer runs once, even for an empty span.
PORK_EQUIVALENT(single)
int init_once(std::span<const int> v) {
  PORK_PRE(v.size() <= 1);
  int s = -1;
  for (++s; int x : v) s += x % 100;
  return s;
}

PORK_EQUIVALENT(single)
int init_twice_would_match(std::span<const int> v) {
  PORK_PRE(v.size() <= 1);
  int s = -2;
  for (++s; int x : v) s += x % 100;
  return s;
}

// A range-for captures both iterators. An index loop rereads v.size().
int two_terms(const int* p, std::size_t n) {
  PORK_PRE(n <= 2);
  PORK_PRE(p != nullptr);
  return int(n) + (n ? 1 : 0);
}

PORK_EQUIVALENT(two_terms)
int shortened(std::span<const int> v) {
  PORK_PRE(v.size() <= 2);
  int s = 0;
  for (int y : v) ++s;
  for (int x : v) { ++s; v = {}; }
  return s;
}

int twice(const int* p, std::size_t n) {
  PORK_PRE(n <= 2);
  PORK_PRE(p != nullptr);
  return 2 * int(n);
}
PORK_EQUIVALENT(twice)
int rebound(std::span<const int> v) {
  PORK_PRE(v.size() <= 2);
  int s = 0;
  for (int y : v) ++s;
  for (int x : v) { ++s; v = {}; }
  return s + int(v.size());
}
PORK_EQUIVALENT(two_terms)
int reread(std::span<const int> v) {
  PORK_PRE(v.size() <= 2);
  int s = 0;
  for (int y : v) ++s;
  for (std::size_t i = 0; i < v.size(); ++i) { ++s; v = {}; }
  return s;
}
