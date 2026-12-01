// Kod som väljs med kompilatorns egna makron (STN-131). pork förbehandlar som
// clang, men bygget kan använda en annan kompilator: då är koden en annan än
// den analysen såg.
#include <vector>

// --- avvisas ------------------------------------------------------------------

// rules: STN-131
// expect: not-stone: is written in code under a condition on __clang__
int by_clang(std::vector<int>& v) {
#if defined(__clang__)
  const int& r = v[0];
  const int out = r;
  v.push_back(1);
  return out;
#else
  const int& r = v[0];
  v.push_back(1);
  return r;
#endif
}

// rules: STN-131
// expect: not-stone: is written in code under a condition on __GNUC__
int by_gnuc_version(std::vector<int>& v) {
#if __GNUC__ >= 5
  const int& r = v[0];
  v.push_back(1);
  return r;
#else
  const int& r = v[0];
  const int out = r;
  v.push_back(1);
  return out;
#endif
}

#if defined(__GNUC__) && !defined(__clang__)
inline int touch(std::vector<int>& v) {
  v.push_back(2);
  return 0;
}
#else
// rules: STN-131
// expect: not-stone: is written in code under a condition on __GNUC__
inline int touch(std::vector<int>& v) { return v[0] - v[0]; }
#endif

// rules: STN-131
// expect: not-stone: uses 'touch', declared under a condition on __GNUC__
int by_helper(std::vector<int>& v) {
  const int& r = v[0];
  const int k = touch(v);
  return r + k;
}

#ifdef __clang__
#define POKE(v) static_cast<void>(0)
#else
#define POKE(v) (v).push_back(3)
#endif

// rules: STN-131
// expect: not-stone: uses macro 'POKE', defined under a condition on __clang__
int by_macro(std::vector<int>& v) {
  const int& r = v[0];
  POKE(v);
  return r;
}

#if __has_builtin(__builtin_expect)
struct Pair {
  int a;
  int b;
};
#else
struct Pair {
  int a;
};
#endif

// rules: STN-131
// expect: not-stone: declared under a condition on __has_builtin
int by_type(const Pair& p) { return p.a; }

// --- godtas -------------------------------------------------------------------

// Villkor på språket och plattformen styrs av kompileringskommandot.
// rules: STN-131
// expect: stone: assuming
int by_language(const std::vector<int>& v) {
#if __cplusplus >= 202002L
  return v[0];
#else
  return 0;
#endif
}

// rules: STN-131
// expect: stone: assuming
int outside(const std::vector<int>& v) { return v[0]; }
