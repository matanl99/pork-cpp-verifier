// En tilldelning `p = ...` ger p ett nytt värde: lånet i det gamla värdet
// används inte efter den (STN-62, levande variabler).

#include <vector>

// rules: STN-62
// expect: stone: assuming
unsigned reassigned(std::vector<unsigned>& v) {
  const std::vector<unsigned>& cv = v;
  const unsigned* p = &cv[0];
  unsigned first = *p;
  v.push_back(1);
  p = &cv[0];
  return first + *p;
}

// rules: STN-62
// expect: stone: assuming
unsigned reassigned_in_loop(std::vector<unsigned>& v) {
  const std::vector<unsigned>& cv = v;
  const unsigned* p = &cv[0];
  unsigned sum = 0;
  for (unsigned i = 0; i < 3; ++i) {
    sum += *p;
    v.push_back(i);
    p = &cv[0];
  }
  return sum;
}

// En väg som inte tilldelar behåller det gamla lånet.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'p' borrows 'v[*]' and is used later
unsigned assigned_on_one_path(std::vector<unsigned>& v, bool c) {
  const std::vector<unsigned>& cv = v;
  const unsigned* p = &cv[0];
  v.push_back(1);
  if (c) p = &cv[0];
  return *p;
}

// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'p' borrows 'v[*]' and is used later
unsigned skipped_in_loop(std::vector<unsigned>& v) {
  const std::vector<unsigned>& cv = v;
  const unsigned* p = &cv[0];
  unsigned sum = 0;
  for (unsigned i = 0; i < 3; ++i) {
    sum += *p;
    v.push_back(i);
    if (i == 1) continue;
    p = &cv[0];
  }
  return sum;
}

// En kopia behåller lånet när originalet tilldelas.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'q' borrows 'v[*]' and is used later
unsigned copy_keeps_loan(std::vector<unsigned>& v) {
  const std::vector<unsigned>& cv = v;
  const unsigned* p = &cv[0];
  const unsigned* q = p;
  p = nullptr;
  v.push_back(1);
  return *q + (p ? 1u : 0u);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"reassigned", [] { std::vector<unsigned> v{2}; return reassigned(v) == 4 ? 0 : 1; }},
    {"reassigned_in_loop", [] { std::vector<unsigned> v{2}; return reassigned_in_loop(v) == 6 ? 0 : 1; }},
    {"assigned_on_one_path", [] { std::vector<unsigned> v{2}; return assigned_on_one_path(v, false) == 2 ? 0 : 0; }},
    {"skipped_in_loop", [] { std::vector<unsigned> v{2}; return skipped_in_loop(v) == 6 ? 0 : 0; }},
    {"copy_keeps_loan", [] { std::vector<unsigned> v{2}; return copy_keeps_loan(v) == 2 ? 0 : 0; }})
#endif
