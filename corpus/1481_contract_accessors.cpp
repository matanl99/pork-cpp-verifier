// pork-args: --silver
// std-trust: builtin
#include <pork/annotations.hpp>
#include <algorithm>
#include <array>
#include <vector>

using Codes = std::array<int, 16>;

// A result passed by value selects the non-const overloads.
// rules: STN-21, SLV-18
// expect: silver: assuming
Codes make_codes() {
  PORK_POST(Codes r, std::all_of(r.begin(), r.end(), [](int x) { return x >= 0 && x < 16; }));
  return Codes{};
}

// rules: STN-21, SLV-18
// expect: silver: assuming
void fill_codes(std::vector<int>& v) {
  PORK_PRE(v.size() <= 8);
  PORK_POST(void, std::all_of(v.begin(), v.end(), [](int x) { return x >= 0 && x < 16; }));
  for (auto& x : v) x = 3;
}

// rules: STN-21, SLV-17
// expect: silver: assuming
int lookup(Codes& a, const Codes& table) {
  PORK_PRE(std::all_of(a.begin(), a.end(), [](int x) { return x >= 0 && x < 16; }));
  return table[static_cast<unsigned>(a[0])];
}

// rules: STN-21, SLV-18
// expect: stone: not silver (error): postcondition of 'wrong_code'
Codes wrong_code() {
  PORK_POST(Codes r, std::none_of(r.begin(), r.end(), [](int x) { return x < 0; }));
  Codes a{};
  a[15] = -1;
  return a;
}

// Reading through the result is allowed. Writing through it is not.
// rules: STN-21, SLV-17, SLV-18
// expect: silver: assuming
int first_code(Codes& a) {
  PORK_PRE(a.front() >= 0);
  PORK_POST(int r, r == a[0]);
  return a[0];
}

// The algorithm may call the predicate with a writable reference.
// rules: STN-21, STN-156
// expect: not-stone: which may change the elements it is given
void writes_element(std::vector<int>& v) {
  PORK_POST(void, std::all_of(v.begin(), v.end(), [](int& x) { x = 0; return true; }));
}

// rules: STN-20, STN-21
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::clear'
void changes_size(std::vector<int>& v) {
  PORK_PRE((v.clear(), true));
}
