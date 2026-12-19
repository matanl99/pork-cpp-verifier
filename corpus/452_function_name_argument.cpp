// STN-79: a function name as the callable argument of a std function that
// calls it before it returns is a lambda without captures: the function is
// a callee.
// std-trust: builtin

#include <algorithm>
#include <cctype>
#include <string>
#include <vector>

// rules: STN-79
// expect: stone
bool positive(int x) { return x > 0; }

// rules: STN-79
// expect: stone: assuming std::count_if
long count_positive(const std::vector<int>& v) { return std::count_if(v.begin(), v.end(), positive); }

// rules: STN-79
// expect: stone: assuming std::count_if
long count_positive_addr(const std::vector<int>& v) { return std::count_if(v.begin(), v.end(), &positive); }

// rules: STN-79
// expect: stone
bool less_abs(int a, int b) { return (a < 0 ? -a : a) < (b < 0 ? -b : b); }

// rules: STN-79
// expect: stone: assuming std::sort
void sort_abs(std::vector<int>& v) { std::sort(v.begin(), v.end(), less_abs); }

// A trusted C function.
// rules: STN-79, STN-4
// expect: stone: assuming
void shout(std::string& s) { std::transform(s.begin(), s.end(), s.begin(), ::toupper); }

int hits = 0;
// rules: STN-79
// expect: not-stone: uses variable 'hits' with static storage
bool counted(int x) {
  ++hits;
  return x > 0;
}

// The callee's verdict counts.
// rules: STN-79
// expect: not-stone: calls non-stone 'counted'
long count_counted(const std::vector<int>& v) { return std::count_if(v.begin(), v.end(), counted); }

// An indirect call.
// rules: STN-79
// expect: not-stone: parameter 'f' has type bool (*)(int)
long count_with(const std::vector<int>& v, bool (*f)(int)) { return std::count_if(v.begin(), v.end(), f); }

// STN-223: the calls in this unit give 'f' only 'positive'; the verdict
// holds for that target.
// rules: STN-223
// expect: stone: assuming function pointer 'f' of 'apply' is 'positive'
bool apply(bool (*f)(int), int x) { return f(x); }

// rules: STN-223
// expect: stone: assuming function pointer 'f' of 'apply' is 'positive'
bool apply_positive(int x) { return apply(positive, x); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"count_positive", [] {
       std::vector<int> v{-1, 2, 3};
       return count_positive(v) == 2 && count_positive_addr(v) == 2 ? 0 : 1;
     }},
    {"sort_abs", [] {
       std::vector<int> v{-3, 1, 2};
       sort_abs(v);
       return v[0] == 1 && v[2] == -3 ? 0 : 1;
     }},
    {"shout", [] {
       std::string s = "ab";
       shout(s);
       return s == "AB" ? 0 : 1;
     }},
    {"count_counted", [] {
       std::vector<int> v{1};
       return count_counted(v) == 1 ? 0 : 1;
     }})
#endif
