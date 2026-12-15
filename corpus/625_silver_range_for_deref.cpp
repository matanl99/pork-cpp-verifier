// pork-args: --silver --vector-bound 4
//
// STN-151, SLV-50: a range-for over `*p`, p an observing pointer (STN-112),
// is a range-for over what p points to, as `const auto& r = *p; for (... :
// r)`: `*p` is an lvalue, not a temporary. The range is bound once
// ([stmt.ranged]), so p may be reseated in the body; p shall be non-null
// where the loop starts (STN-160), and the container may not change while
// the loop runs (the loan model).
// std-trust: builtin
#include <cstddef>
#include <map>
#include <pork/annotations.hpp>
#include <variant>
#include <vector>

// rules: STN-151, SLV-50
// expect: silver: assuming
std::size_t count_positive(const std::vector<int>* a) {
  std::size_t n = 0;
  if (a != nullptr)
    for (const int& x : *a) n += x > 0 ? 1 : 0;
  return n;
}

// The range from std::get_if, as a JSON writer walks an array.
using Value = std::variant<int, std::vector<int>>;

// rules: STN-151, SLV-50
// expect: silver: assuming
std::size_t elements(const Value& v) {
  std::size_t n = 0;
  if (const auto* a = std::get_if<std::vector<int>>(&v))
    for (const int& x : *a) n += x != 0 ? 1 : 0;
  return n;
}

// rules: STN-151, SLV-50
// expect: silver: assuming
void zero_all(std::vector<int>* a) {
  if (a == nullptr) return;
  for (int& x : *a) x = 0;
}

// The range is bound once: reseating p in the body does not change it.
// rules: STN-151, SLV-50
// expect: silver: assuming
std::size_t reseat_in_body(const std::vector<int>* a, const std::vector<int>* b) {
  PORK_POST(std::size_t r, a == nullptr || b == nullptr || r == a->size());
  std::size_t n = 0;
  if (a == nullptr || b == nullptr) return 0;
  const std::vector<int>* p = a;
  for (const int& x : *p) {
    static_cast<void>(x);
    ++n;
    p = b;
  }
  return n;
}

// rules: STN-151, SLV-58
// expect: silver: assuming
std::size_t map_entries(const std::map<int, int>* m) {
  std::size_t n = 0;
  if (m != nullptr)
    for (const auto& [k, v] : *m) n += k < v ? 1 : 0;
  return n;
}

// Unchecked: the caller shall pass a non-null pointer (`requires non-null 'a'`).
// rules: STN-151, STN-160, SLV-50
// expect: silver: assuming
std::size_t unchecked(const std::vector<int>* a) {
  std::size_t n = 0;
  for (const int& x : *a) n += x > 0 ? 1 : 0;
  return n;
}

// rules: STN-151, STN-62
// expect: not-stone: loans: changes 'a[*]' while the range-for iterator borrows
void clear_in_body(std::vector<int>* a) {
  if (a == nullptr) return;
  for (int& x : *a) {
    x = 0;
    a->clear();
  }
}

// rules: STN-151, SLV-50
// expect: stone: not silver: postcondition of 'count_wrong'
std::size_t count_wrong(const std::vector<int>* a) {
  PORK_POST(std::size_t r, r == 0);
  std::size_t n = 0;
  if (a != nullptr)
    for (const int& x : *a) n += x > 0 ? 1 : 0;
  return n;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"count_positive", [] { std::vector<int> v{1, -2, 3}; return count_positive(&v) == 2u ? 0 : 1; }},
    {"elements", [] { Value v{std::vector<int>{0, 4}}; return elements(v) == 1u ? 0 : 1; }},
    {"zero_all", [] { std::vector<int> v{1, 2}; zero_all(&v); return v[0] == 0 && v[1] == 0 ? 0 : 1; }},
    {"reseat_in_body", [] { std::vector<int> a{1, 2, 3}, b{4}; return reseat_in_body(&a, &b) == 3u ? 0 : 1; }},
    {"map_entries", [] { std::map<int, int> m{{1, 2}, {3, 1}}; return map_entries(&m) == 1u ? 0 : 1; }})
#endif
