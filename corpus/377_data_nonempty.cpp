// P-32 (STN-112): data() på std::vector, std::span och std::string_view är
// null bara när objektet är tomt ([vector.data], [span.obs],
// [string.view.access]); raderna i summaries/std.txt har resultNullIfEmpty.
// Lånemodellen följer tomheten som för unique_ptr (STN-89), men en parameter
// får vara tom vid ingången: bara en kontroll (`empty()`, `size() == 0`,
// `size() != 0`, `size() > 0`, också genom `!`, `&&`, `||`, `?:`) eller ett
// känt icke-tomt ursprung (en span ur ett kontrollerat objekt, en
// std::array<T, N> eller std::span<T, N> med N > 0) gör data() icke-null.
// Varje ändring av objektet, och varje anrop som får ändra det, glömmer det.

#include <array>
#include <span>
#include <string_view>
#include <vector>

void drop(std::vector<int>& v);

// rules: STN-112
// expect: stone: assuming
// loans: ok
int vec_checked(const std::vector<int>& v) {
  if (v.empty()) return 0;
  const int* p = v.data();
  return *p;
}

// rules: STN-112
// expect: stone: assuming
// loans: ok
int span_from_checked(std::vector<int>& v) {
  if (v.empty()) return 0;
  std::span<int> s{v};
  return *s.data();
}

// rules: STN-112
// expect: stone: assuming
// loans: ok
int span_size_checked(std::span<const int> s) {
  if (s.size() == 0) return 0;
  return *s.data();
}

// rules: STN-112
// expect: stone: assuming
// loans: ok
int view_checked(std::string_view v) { return !v.empty() ? *v.data() : 0; }

// rules: STN-112
// expect: stone: assuming
// loans: ok
int span_of_array(std::array<int, 3>& a) {
  std::span<int> s{a};
  return *s.data();
}

// rules: STN-112
// expect: stone: assuming
// loans: ok
int fixed_extent(std::span<const int, 2> s) { return *s.data(); }

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int unchecked(std::span<const int> s) { return *s.data(); }

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int empty_extent(std::span<const int, 0> s) { return *s.data(); }

// Kontrollen gäller fram till clear(). ASan ser inte felet: clear() frigör
// inget, data() pekar på det gamla minnet (körningen nedan är tyst).
// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int check_then_clear(std::vector<int>& v) {
  if (v.empty()) return 0;
  v.clear();
  return *v.data();
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int check_then_call(std::vector<int>& v) {
  if (v.empty()) return 0;
  drop(v);
  return *v.data();
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int wrong_branch(std::span<const int> s) {
  if (s.empty()) return *s.data();
  return 0;
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int subspan(std::span<const int> s) {
  if (s.empty()) return 0;
  return *s.subspan(1).data();
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
// loans: rejected: dereferences a pointer, which may be null
int other_vector(const std::vector<int>& v, const std::vector<int>& w) {
  if (v.empty()) return 0;
  return *w.data();
}

// rules: STN-112
// expect: stone: assuming
// loans: ok
void drop(std::vector<int>& v) { v.clear(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"vec_checked", [] { std::vector<int> v; return vec_checked(v); }},
    {"vec_checked#2", [] { std::vector<int> v{7}; return vec_checked(v) == 7 ? 0 : 1; }},
    {"span_from_checked", [] { std::vector<int> v; return span_from_checked(v); }},
    {"span_size_checked", [] { return span_size_checked({}); }},
    {"view_checked", [] { return view_checked({}); }},
    {"span_of_array", [] { std::array<int, 3> a{4, 5, 6}; return span_of_array(a) == 4 ? 0 : 1; }},
    {"unchecked", [] { return unchecked({}); }},
    {"check_then_clear", [] { std::vector<int> v{1}; return check_then_clear(v) == 99 ? 1 : 0; }},
    {"check_then_call", [] { std::vector<int> v{1}; return check_then_call(v) == 99 ? 1 : 0; }},
    {"other_vector", [] { std::vector<int> v{1}, w; return other_vector(v, w); }})
#endif
