// STN-131, fall som missades (granskning av ClangFactsSource 2026-12-04):
// CF3 eget konfigurationsmakro, CF4 #include i en grupp, CF5 konstruktorns
// medlemsinitierare, CF6 typer i kast/sizeof och fält, CF8 kompilatormakron i
// koden och __cpp_*.

#ifdef __clang__
#include "compiler.hpp"
#else
inline int width() { return 8; }
constexpr int kW = 8;
#endif

// rules: STN-131
// expect: not-stone: uses 'kW', declared under a condition on __clang__
int via_include(const int x) { return x + kW; }

// rules: STN-131
// expect: not-stone: uses 'width', declared under a condition on __clang__
int via_call(const int x) { return x + width(); }

#if defined(__GNUC__) && !defined(__clang__)
#define HAVE_FAST 1
#endif
#ifdef HAVE_FAST
int pick(const int x) { return x * 2; }
#else
// rules: STN-131
// expect: not-stone: is written in code under a condition on HAVE_FAST
int pick(const int x) { return x + 1; }
#endif

#ifdef __clang__
typedef int wide;
constexpr int kSize = 4;
#else
typedef long long wide;
constexpr int kSize = 8;
#endif

struct S {
  int n;
  // rules: STN-131
  // expect: not-stone: uses 'kSize', declared under a condition on __clang__
  S() : n(kSize) {}
};

// rules: STN-131
// expect: not-stone: uses 'wide', declared under a condition on __clang__
int cast_only(const int x) { return static_cast<int>(sizeof(wide)) + x; }

struct T {
  int a[kSize];
};
// rules: STN-131
// expect: not-stone: uses 'kSize', declared under a condition on __clang__
int layout(const T& t) { return t.a[0]; }

// rules: STN-131
// expect: not-stone: uses the compiler macro '__GNUC__'
int direct(const int x) { return x + __GNUC__; }

#ifdef __cpp_size_t_suffix
// rules: STN-131
// expect: not-stone: is written in code under a condition on __cpp_size_t_suffix
int feat(const int x) { return x; }
#endif

// rules: STN-131
// expect: stone
int plain(const int x) { return x + 1; }
