// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
#include <pork/annotations.hpp>

// rules: STN-131, BRZ-2
// expect: silver
int same(int x) {
  PORK_DEPENDS_RESULT(x);
#if __cpp_lib_patch_probe
  return x ^ 3;
#else
    return x ^ 3;
#endif
}

// rules: STN-131
// expect: silver
unsigned feature_present() {
#ifdef __cpp_consteval
  return 42;
#else
  return 42;
#endif
}

// rules: STN-131
// expect: silver
int absent(int x) {
#ifndef __cpp_lib_patch_probe
  return x;
#else
  return x;
#endif
}

// rules: STN-131
// expect: stone: not silver: division by zero
int unsafe(int x) {
#if __cpp_lib_patch_probe
  return 8 / x;
#else
  return 8 / x;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int different(int x) {
#if __cpp_lib_patch_probe
  return x;
#else
  return x + 1;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int effect(int& x) {
#if __cpp_lib_patch_probe
  return ++x;
#else
  return x;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int location() {
#if __cpp_lib_patch_probe
  return __LINE__;
#else
  return __LINE__;
#endif
}

#define PICK(x) ((x) ^ 1)

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int indirect(int x) {
#if __cpp_lib_patch_probe
  return PICK(x);
#else
  return PICK(x);
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int other_type() {
#if __cpp_lib_patch_probe
  return 1u;
#else
  return 1;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int missing() {
#if __cpp_lib_patch_probe
  return 1;
#endif
  return 1;
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int hidden(int x) {
#if __cpp_lib_patch_probe
  return x;
#else
  [[maybe_unused]] int y = x;
  return x;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int other_group(int x) {
#if __cpp_lib_patch_probe
  x ^= 2;
#else
  x ^= 3;
#endif
#if __cpp_lib_patch_probe
  return x;
#else
  return x;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __clang__
int compiler_specific(int x) {
#ifdef __clang__
  return x;
#else
  return x;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int update(int x) {
#if __cpp_lib_patch_probe
  return ++x;
#else
  return ++x;
#endif
}

struct Box {
  int value;
};

// rules: STN-131
// expect: silver
int operator+(Box v, int n) { return v.value ^ n; }

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int overloaded(Box x) {
#if __cpp_lib_patch_probe
  return x + 3;
#else
  return x + 3;
#endif
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int declaration(int x) {
#if __cpp_lib_patch_probe
  [[maybe_unused]] int y = x;
#else
  int y = x;
#endif
  return y;
}

// rules: STN-131
// expect: not-stone: condition on __cpp_lib_patch_probe
int hidden_operator(int x) {
#if __cpp_lib_patch_probe
  return + +x;
#else
  return ++x;
#endif
}
