// SLV-79: std::array<T, 0> översätts: size() är 0, empty() är sant, == är sant,
// ordningen är lika, och front(), back() och varje index är fynd
// ([array.zero]: front/back är odefinierade). I C har structen v[1], som
// aldrig används.
// pork-args: --silver
#include <array>
#include <cassert>

// rules: SLV-79
// expect: silver: assuming
int zero_size(const std::array<int, 0>& a) { return static_cast<int>(a.size()); }

// rules: SLV-79
// expect: silver: assuming
bool zero_empty(const std::array<int, 0>& a) { return a.empty(); }

// rules: SLV-79
// expect: stone: not silver: precondition of 'std::array::front': !empty()
int zero_front(const std::array<int, 0>& a) { return a.front(); }

// rules: SLV-79
// expect: stone: not silver: precondition of 'std::array::back': !empty()
int zero_back(const std::array<int, 0>& a) { return a.back(); }

// rules: SLV-79
// expect: stone: not silver: precondition of 'std::array::operator[]': index < size()
int zero_index(const std::array<int, 0>& a, unsigned i) { return a[i]; }

// rules: SLV-79
// expect: silver: assuming
void zero_locals() {
  std::array<int, 0> a{};
  std::array<int, 0> b{};
  assert(a == b && a.empty() && a.size() == 0);
  assert(!(a < b) && a <= b);
}

// rules: SLV-79
// expect: stone: not silver: assertion '!a.empty()'
void zero_wrong() {
  std::array<int, 0> a{};
  assert(!a.empty());
}

struct Holder {
  std::array<double, 0> none;
  int k;
};

// rules: SLV-79
// expect: silver: assuming
int holder(const Holder& h) { return h.k + static_cast<int>(h.none.size()); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"zero_size", [] { std::array<int, 0> a{}; return zero_size(a); }},
    {"zero_empty", [] { std::array<int, 0> a{}; return zero_empty(a) ? 0 : 1; }},
    {"zero_locals", [] { zero_locals(); return 0; }},
    {"zero_wrong", [] { zero_wrong(); return 0; }},
    {"holder", [] { Holder h{{}, 3}; return holder(h) == 3 ? 0 : 1; }})
#endif
