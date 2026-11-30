// En tilldelning genom en referens (`r = 3`) är en skrivning genom r, inte en
// ny bindning: lånet r bär används där (STN-62, STN-127). clangs
// LiveVariables räknar den som en definition av r, så lånet dog för tidigt
// och skrivningen gick till frigjort minne. Samma för en bindning i
// `auto& [a, b] = e`.
// Hittat i en granskning (testsamlingen, false_stone_write_through_dead_ref).
#include <memory>
#include <vector>

// rules: STN-62, STN-127
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int idx_write(std::vector<int>& v) {
  int& r = v[0];
  v.push_back(1);
  r = 3;
  return 0;
}

// rules: STN-62, STN-127
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int clear_write(std::vector<int>& v) {
  int& r = v[0];
  v.clear();
  v.shrink_to_fit();
  r = 1;
  return 0;
}

// rules: STN-62, STN-127
// expect: not-stone: loans:
int reset_write(std::unique_ptr<int>& p) {
  int& r = *p;
  p.reset();
  r = 3;
  return 0;
}

struct Q {
  int a;
  int b;
};

// rules: STN-62, STN-84, STN-127
// expect: not-stone: loans: changes 'v' while '[a, b]' borrows 'v[*]' and is used later
int binding_write(std::vector<Q>& v) {
  auto& [a, b] = v[0];
  v.push_back(Q{1, 2});
  a = 3;
  return b;
}

// rules: STN-62, STN-127
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int loop_write(std::vector<int>& v, const int n) {
  int& r = v[0];
  for (int i = 0; i < n; ++i) {
    if (i == 1) r = 3;
    v.push_back(i);
  }
  return 0;
}

// --- Godkänns ---

// rules: STN-62, STN-127
// expect: stone: assuming
int write_before(std::vector<int>& v) {
  int& r = v[0];
  r = 3;
  v.push_back(1);
  return 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
namespace {
std::vector<int> one() {
  std::vector<int> v{1};
  v.shrink_to_fit();
  return v;
}
}  // namespace
PORK_RUN_CASES(
    {"idx_write", [] { auto v = one(); return idx_write(v); }},
    {"clear_write", [] { auto v = one(); return clear_write(v); }},
    {"reset_write", [] { auto p = std::make_unique<int>(1); return reset_write(p); }},
    {"binding_write",
     [] {
       std::vector<Q> v{Q{1, 2}};
       v.shrink_to_fit();
       return binding_write(v) == 2 ? 0 : 1;
     }},
    {"loop_write", [] { auto v = one(); return loop_write(v, 3); }},
    {"write_before", [] { auto v = one(); return write_before(v); }})
#endif
