// Läsande std-algoritmer över en const vy (STN-153): std.txt säger att
// count, count_if, all_of/any_of/none_of, is_sorted, binary_search,
// distance och ranges::size bara läser. Ett predikat som bara får läsa
// (STN-156) gör inte anropet skrivande.
#include <algorithm>
#include <iterator>
#include <numeric>
#include <ranges>
#include <span>
#include <vector>

struct H {
  std::span<int> s;
};
struct HS {
  std::span<std::span<int>> s;
};

// --- godtas -------------------------------------------------------------------

// rules: STN-153
// expect: stone: assuming
long count(const H& h, int x) { return std::count(h.s.begin(), h.s.end(), x); }

// rules: STN-153
// expect: stone: assuming
long distance(const H& h) { return std::distance(h.s.begin(), h.s.end()); }

// rules: STN-153
// expect: stone: assuming
long ranges_count(const H& h, int x) { return std::ranges::count(h.s, x); }

// rules: STN-153
// expect: stone: assuming
long ranges_size(const H& h) { return static_cast<long>(std::ranges::size(h.s)); }

// rules: STN-153
// expect: stone: assuming
bool search(const std::vector<int>& v) { return std::binary_search(v.begin(), v.end(), 3); }

// rules: STN-156
// expect: stone: assuming
long count_if(const H& h) { return std::count_if(h.s.begin(), h.s.end(), [](int v) { return v > 0; }); }

// rules: STN-156
// expect: stone: assuming
bool all(const H& h) { return std::all_of(h.s.begin(), h.s.end(), [](const int& v) { return v > 0; }); }

// rules: STN-156
// expect: stone: assuming
bool ranges_any(const H& h) { return std::ranges::any_of(h.s, [](const auto& v) { return v > 0; }); }

// --- avvisas ------------------------------------------------------------------

// accumulate: resultatet byggs ur init och elementen, raden ger bara roller.
// rules: STN-153
// expect: not-stone: writable view through a const std::span<int>
int accumulate(const H& h) { return std::accumulate(h.s.begin(), h.s.end(), 0); }

// Predikatet skriver genom sin int&-parameter.
// rules: STN-156
// expect: not-stone: writable view through a const std::span<int>
long writes_element(const H& h) {
  return std::count_if(h.s.begin(), h.s.end(), [](int& v) {
    v = 0;
    return true;
  });
}

// En generisk lambda som härleder int&.
// rules: STN-156
// expect: not-stone: writable view through a const std::span<int>
long generic_ref(const H& h) {
  return std::count_if(h.s.begin(), h.s.end(), [](auto& v) {
    v = 0;
    return true;
  });
}

// Elementet är en skrivbar vy, kopierad in i lambdan.
// rules: STN-156
// expect: not-stone: writable view through a const std::span<std::span<int>>
long inner_view(const HS& h) {
  return std::count_if(h.s.begin(), h.s.end(), [](std::span<int> v) {
    v[0] = 1;
    return true;
  });
}

// Lambdan fångar h och skriver genom den.
// rules: STN-156, STN-123
// expect: not-stone: in lambda argument: writable access through a const std::span<int>
long captured(const H& h) {
  return std::count_if(h.s.begin(), h.s.end(), [&h](int v) {
    h.s[0] = v;
    return true;
  });
}

#ifdef PORK_RUN
#include <pork/run.hpp>
static int data[3] = {1, 2, 3};
static H mk() { return H{std::span<int>(data)}; }
PORK_RUN_CASES({"count", [] { return count(mk(), 2) == 1 ? 0 : 1; }},
               {"distance", [] { return distance(mk()) == 3 ? 0 : 1; }},
               {"ranges_count", [] { return ranges_count(mk(), 2) == 1 ? 0 : 1; }},
               {"ranges_size", [] { return ranges_size(mk()) == 3 ? 0 : 1; }},
               {"search", [] { return search({1, 3}) ? 0 : 1; }},
               {"count_if", [] { return count_if(mk()) == 3 ? 0 : 1; }},
               {"all", [] { return all(mk()) ? 0 : 1; }},
               {"ranges_any", [] { return ranges_any(mk()) ? 0 : 1; }},
               {"accumulate", [] { return accumulate(mk()) == 6 ? 0 : 1; }})
#endif
