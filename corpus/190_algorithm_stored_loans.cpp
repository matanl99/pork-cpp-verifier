// Lån som std-algoritmer lagrar genom en utdataiterator (STN-117). Lånet
// syntes inte; ASan: heap-use-after-free. Hittat i en granskning
// (testsamlingen, false_stone_algorithm_stored_loan).

#include <algorithm>
#include <span>
#include <vector>

struct View {
  std::span<const unsigned> s;
};

// rules: STN-117
// expect: stone: assuming
unsigned first(const std::vector<View>& vs) { return vs.empty() || vs[0].s.empty() ? 0u : vs[0].s[0]; }

// rules: STN-117
// expect: not-stone: loans: changes 'v' while 'vs' borrows 'v[*]' and is used later
unsigned via_fill(std::vector<unsigned>& v) {
  std::vector<View> vs;
  vs.emplace_back();
  const View w{v};
  std::fill(vs.begin(), vs.end(), w);
  v.push_back(1u);
  return first(vs);
}

// rules: STN-117
// expect: not-stone: loans: changes 'v' while 'dst' borrows 'v[*]' and is used later
unsigned via_copy(std::vector<unsigned>& v) {
  const View w{v};
  std::vector<View> src;
  src.push_back(w);
  std::vector<View> dst;
  dst.emplace_back();
  std::copy(src.begin(), src.end(), dst.begin());
  v.push_back(1u);
  return first(dst);
}

// rules: STN-117
// expect: not-stone: loans: changes 'v' while 'dst' borrows 'v[*]' and is used later
unsigned via_transform(std::vector<unsigned>& v) {
  std::vector<unsigned> src{1u};
  std::vector<View> dst;
  dst.emplace_back();
  std::transform(src.begin(), src.end(), dst.begin(), [&v](unsigned) { return View{v}; });
  v.push_back(1u);
  return first(dst);
}

// rules: STN-117
// expect: not-stone: loans: changes 'v' while 'a' borrows 'v[*]' and is used later
unsigned via_swap_ranges(std::vector<unsigned>& v) {
  std::vector<View> a;
  a.emplace_back();
  std::vector<View> b;
  b.push_back(View{v});
  std::swap_ranges(a.begin(), a.end(), b.begin());
  v.push_back(1u);
  return first(a);
}

// Kopian håller det källan håller, inte ett lån av källan: källan får dö.
// rules: STN-117
// expect: not-stone: loans: changes 'v' while 'dst' borrows 'v[*]' and is used later
unsigned source_dies(std::vector<unsigned>& v) {
  std::vector<View> dst;
  dst.emplace_back();
  {
    std::vector<View> src;
    src.push_back(View{v});
    std::copy(src.begin(), src.end(), dst.begin());
  }
  v.push_back(1u);
  return first(dst);
}

// rules: STN-117
// expect: stone: assuming
unsigned source_dies_unchanged(const std::vector<unsigned>& v) {
  std::vector<View> dst;
  dst.emplace_back();
  {
    std::vector<View> src;
    src.push_back(View{v});
    std::copy(src.begin(), src.end(), dst.begin());
  }
  return first(dst);
}

// Tal: inga lån.
// rules: STN-117
// expect: stone: assuming
unsigned plain_values(std::vector<unsigned>& v) {
  std::vector<unsigned> d;
  d.push_back(0u);
  std::copy(v.begin(), v.begin() + 1, d.begin());
  v.push_back(1u);
  return d[0];
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"via_fill", [] { std::vector<unsigned> v{1u}; return static_cast<int>(via_fill(v) != 1u); }},
    {"via_copy", [] { std::vector<unsigned> v{1u}; return static_cast<int>(via_copy(v) != 1u); }},
    {"via_transform", [] { std::vector<unsigned> v{1u}; return static_cast<int>(via_transform(v) != 1u); }},
    {"via_swap_ranges", [] { std::vector<unsigned> v{1u}; return static_cast<int>(via_swap_ranges(v) != 1u); }},
    {"source_dies", [] { std::vector<unsigned> v{1u}; return static_cast<int>(source_dies(v) != 1u); }},
    {"source_dies_unchanged", [] { std::vector<unsigned> v{1u}; return static_cast<int>(source_dies_unchanged(v) != 1u); }},
    {"plain_values", [] { std::vector<unsigned> v{1u}; return static_cast<int>(plain_values(v) != 1u); }})
#endif
