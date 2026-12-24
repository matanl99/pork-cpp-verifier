#include <pork/annotations.hpp>
#include <span>

int first(const int* p, std::size_t n) {
  PORK_PRE(n <= 8);
  PORK_PRE(n == 0 || p != nullptr);
  return n == 0 || !p ? 0 : *p;
}

PORK_EQUIVALENT(first)
int head(std::span<const int> s) {
  PORK_PRE(s.size() <= 8);
  return s.empty() ? 0 : s[0];
}

// The tail is independent of the first element.
PORK_EQUIVALENT(first)
int second(std::span<const int> s) {
  PORK_PRE(s.size() <= 8);
  return s.empty() ? 0 : s[s.size() > 1 ? 1 : 0];
}

PORK_EQUIVALENT(first)
int shorter(std::span<const int> s) {
  PORK_PRE(s.size() <= 7);
  return s.empty() ? 0 : s[0];
}

PORK_EQUIVALENT(first)
int wrong_type(std::span<const unsigned> s) { return 0; }

PORK_EQUIVALENT(first)
int writable(std::span<int> s) { return 0; }

int nullable(const int* p, std::size_t n) {
  PORK_PRE(n <= 8);
  return 0;
}
PORK_EQUIVALENT(nullable)
int cannot_represent(std::span<const int> s) { return 0; }

int empty_case(const int* p, std::size_t n) {
  PORK_PRE(n == 0);
  return p == nullptr ? 0 : 1;
}
PORK_EQUIVALENT(empty_case)
int ignores_empty_pointer(std::span<const int> s) { return 0; }

int any_size(const int* p, std::size_t n) {
  PORK_PRE(p != nullptr);
  return 0;
}
PORK_EQUIVALENT(any_size)
int capped(std::span<const int> s) {
  PORK_PRE(s.size() <= 8);
  return 0;
}

PORK_EQUIVALENT(first)
int fixed_extent(std::span<const int, 8> s) { return s[0]; }

int signed_count(const int* p, int n) { return n; }
PORK_EQUIVALENT(signed_count)
int wrong_count(std::span<const int> s) { return 0; }

// Two pointers of the same signature have no span mapping.
PORK_EQUIVALENT(first)
int still_pointer(const int* p, std::size_t n) { return 0; }

int original(const int* p, std::size_t n) {
  PORK_PRE(n == 3);
  PORK_PRE(p != nullptr);
  return 0;
}

PORK_EQUIVALENT(original)
int changed(std::span<const int> s) {
  PORK_PRE(s.size() == 3);
  return s[1] == 123 && s[2] == 456;
}

PORK_EQUIVALENT(original)
int excluded(std::span<const int> s) {
  PORK_PRE(s.size() == 3);
  PORK_PRE(s[2] != 777);
  return 0;
}

int sum_ptr(const int* p, std::size_t n) {
  PORK_PRE(n <= 4);
  PORK_PRE(n == 0 || p != nullptr);
  int s = 0;
  for (std::size_t i = 0; i < n; i++) s += p[i] % 100;
  return s;
}
PORK_EQUIVALENT(sum_ptr)
int sum_span(std::span<const int> v) {
  PORK_PRE(v.size() <= 4);
  int s = 0;
  for (int x : v) s += x % 100;
  return s;
}
