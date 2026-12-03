// STN-147: en lambda som anropas där den skapas (`[&v] { ... }()`) granskas
// som en lokal lambda som anropas en gång: fångsterna (STN-146 för kopior av
// referenser), kroppen och anropet med fångsterna som argument (läsning
// eller skrivning). Lånemodellen ser lambdan genom temporären.
// pork-args: --silver --vector-growth=0
// (--vector-growth=0: fallen prövar själva gränsen --vector-bound, SLV-85)
#include <cassert>
#include <vector>
#include <pork/annotations.hpp>

// rules: STN-147
// expect: silver: assuming
int first_or_zero(const std::vector<int>& v) {
  return [&v] { return v.empty() ? 0 : v[0]; }();
}

// rules: STN-147
// expect: stone: not silver: std::vector may grow beyond
void push_two(std::vector<int>& v) {
  [&v] { v.push_back(2); }();
}

// Lambdan ändrar v medan r lånar ett element.
// rules: STN-147
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
int grows_while_borrowed(std::vector<int>& v) {
  PORK_PRE(!v.empty());
  int& r = v[0];
  [&v] { v.push_back(2); }();
  return r;
}

// Kopia och argument.
// rules: STN-147
// expect: silver
int times_two(int x) {
  PORK_PRE(x < 100 && x > -100);
  int r = [x](int k) { return x * k; }(2);
  assert(r == 2 * x);
  return r;
}

// rules: STN-147
// expect: stone: not silver: assertion 'r == x'
int times_two_wrong(int x) {
  PORK_PRE(x < 100 && x > 1);
  int r = [x](int k) { return x * k; }(2);
  assert(r == x);
  return r;
}

// Skrivning genom en referensfångst syns efteråt.
// rules: STN-147
// expect: silver
int bump(int x) {
  PORK_PRE(x < 100);
  int y = x;
  [&y] { y = y + 1; }();
  assert(y == x + 1);
  return y;
}

// rules: STN-147
// expect: stone: not silver: arithmetic overflow on signed +
int bump_overflow(int x) {
  int y = x;
  [&y] { y = y + 1; }();
  return y;
}

// rules: STN-147
// expect: not-stone: mutable lambda
int mutable_counter(int x) {
  return [x]() mutable {
    x = 1;
    return x;
  }();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"first_or_zero", [] { std::vector<int> v{5}; return first_or_zero(v) == 5 ? 0 : 1; }},
    {"push_two", [] { std::vector<int> v; push_two(v); return v.size() == 1 ? 0 : 1; }},
    {"grows_while_borrowed", [] { std::vector<int> v{1}; return grows_while_borrowed(v) == 1 ? 0 : 1; }},
    {"times_two", [] { return times_two(4) == 8 ? 0 : 1; }},
    {"times_two_wrong", [] { return times_two_wrong(4) == 8 ? 0 : 1; }},
    {"bump", [] { return bump(4) == 5 ? 0 : 1; }},
    {"bump_overflow", [] { return bump_overflow(2147483647) == 0 ? 0 : 1; }},
    {"mutable_counter", [] { return mutable_counter(3) == 1 ? 0 : 1; }})
#endif
