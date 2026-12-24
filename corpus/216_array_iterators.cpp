// std::array har pekare som iteratorer. Det som godtas för vector (vars
// iteratorer är klasser) ska godtas här också: jämförelsen `r != v.end()`
// läser bara v (STN-74), resultatet av std::find är en position i
// [first, last] och null bara om first är det (STN-77, resultIn), och
// std::ranges::sort är ett tomt objekt som inget pekar in i (STN-70).
// std::transform får skriva tillbaka i samma position (STN-77, sameAs).
#include <algorithm>
#include <array>
#include <iterator>
#include <span>
#include <vector>

using A = std::array<int, 3>;

// --- godtas -------------------------------------------------------------------

// rules: STN-74, STN-77
// expect: stone: assuming
int find_compare(A& v) {
  auto r = std::find(v.begin(), v.end(), 2);
  return r != v.end() ? *r : 0;
}

// rules: STN-77
// expect: stone: assuming
int remove_end(A& v) {
  auto r = std::remove(v.begin(), v.end(), 2);
  return r != v.end() ? *r : 0;
}

// rules: STN-77
// expect: stone: assuming
int rotate_result(A& v) {
  auto m = std::next(v.begin());
  const auto r = std::rotate(v.begin(), m, v.end());
  return r != v.end() ? *r : 0;
}

// rules: STN-70
// expect: stone: assuming
int ranges_sort(A& v) {
  std::ranges::sort(v);
  return v[0];
}

// rules: STN-77
// expect: stone: assuming
int transform_same(A& v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x + 1; });
  return v[0];
}

// rules: STN-77
// expect: stone: assuming
int transform_same_vector(std::vector<int>& v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x + 1; });
  return v.empty() ? 0 : v[0];
}

// Binär form: result får vara first1 eller first2.
// rules: STN-77
// expect: stone: assuming
int transform_binary_same(A& v, const A& w) {
  std::transform(v.begin(), v.end(), w.begin(), v.begin(), [](int a, int b) { return a + b; });
  return v[0];
}

// --- avvisas ------------------------------------------------------------------

// Förskjutet: inte samma position.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::transform' may point into the same object
int transform_shifted(std::vector<int>& v) {
  std::transform(v.begin(), v.end() - 1, v.begin() + 1, [](int x) { return x + 1; });
  return v.empty() ? 0 : v[0];
}

// Samma värde men inte samma uttryck: pork ser inte att de är lika.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::transform' may point into the same object
int transform_other_expression(std::vector<int>& v) {
  auto it = v.begin();
  std::transform(v.begin(), v.end(), it, [](int x) { return x + 1; });
  return v.empty() ? 0 : v[0];
}

// Pekare från data() på en vektor kan vara null; find ger då null.
// rules: STN-112, STN-77
// expect: not-stone: loans: dereferences 'r', which may be null
int find_vector_data(const std::vector<int>& v) {
  const int* first = v.data();
  const int* r = std::find(first, first, 2);
  return *r;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"find_compare", [] { A v{1, 2, 3}; return find_compare(v) == 2 ? 0 : 1; }},
    {"remove_end", [] { A v{1, 2, 3}; return remove_end(v) == 3 ? 0 : 1; }},
    {"rotate_result", [] { A v{1, 2, 3}; return rotate_result(v) == 1 ? 0 : 1; }},
    {"ranges_sort", [] { A v{3, 1, 2}; return ranges_sort(v) == 1 ? 0 : 1; }},
    {"transform_same", [] { A v{1, 2, 3}; return transform_same(v) == 2 ? 0 : 1; }},
    {"transform_same_vector", [] { std::vector<int> v{1}; return transform_same_vector(v) == 2 ? 0 : 1; }},
    {"transform_binary_same", [] { A v{1, 2, 3}; const A w{1, 1, 1}; return transform_binary_same(v, w) == 2 ? 0 : 1; }},
    {"find_vector_data", [] { const std::vector<int> v; return find_vector_data(v) == 12345 ? 1 : 0; }})
#endif

// A span held by *this may point into the caller's array. A value
// parameter owns a separate array, and a loop needs no iterator pair.
struct Writer {
  std::span<char> out;

  // rules: STN-77, STN-239
  // expect: not-stone: 'src[*]' and 'what *this holds
  void by_ref(const std::array<char, 8>& src) { std::copy_n(src.begin(), 4, out.begin()); }

  // rules: STN-77, STN-239
  // expect: stone: assuming std::array::begin, std::copy_n
  void by_value(const std::array<char, 8> src) { std::copy_n(src.begin(), 4, out.begin()); }

  // rules: STN-77
  // expect: stone: assuming std::array::operator[]
  void loop(const std::array<char, 8>& src) {
    for (std::size_t i = 0; i < 4; ++i) out[i] = src[i];
  }
};

// rules: STN-77
// expect: stone: assuming std::array::begin, std::copy_n
void free_ref(std::span<char> out, const std::array<char, 8>& src) {
  std::copy_n(src.begin(), 4, out.begin());
}

// rules: STN-77
// expect: not-stone: ('src[*]'). The algorithm may write through one of them. Use iterators into separate objects
void copy_onto_self(std::array<char, 8>& src) {
  std::copy_n(src.begin(), 4, src.begin());
}
