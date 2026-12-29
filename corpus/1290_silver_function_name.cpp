// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <iostream>
#include <pork/annotations.hpp>
#include <string_view>

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
void direct() { std::cout << __func__ << '\n'; }

struct Log {
  // rules: STN-170, SLV-138
  // expect: silver: assuming output std::cerr
  Log() { std::cerr << __func__; }
};

// rules: STN-170, SLV-138
// expect: silver: assuming output std::clog
void indirect() {
  const char* text = (__func__);
  std::clog << text;
}

// rules: STN-170, SLV-138
// expect: silver: assuming
void emit(const char* text) { std::cout << text; }

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cout
void relay() { emit(__func__); }

// rules: STN-170, SLV-138
// expect: show<int>: silver: assuming
// expect: show<char>: silver: assuming
template <class T> void show(T value) {
  const char* label = __func__;
  std::cerr << __func__ << value << label;
}

// rules: STN-170, SLV-138
// expect: silver: assuming output std::cerr
void both() {
  show(3);
  show('x');
}

// The view reads the compiler's spelling up to its terminator.
// rules: STN-170, SLV-45
// expect: silver: assuming
bool tag() {
  PORK_POST(bool r, r);
  const char* p = __func__;
  return std::string_view(p) == "tag";
}

// rules: STN-170
// expect: not-stone: inserts a value of type
void missing_zero() {
  const char name[] = {'n', 'o'};
  std::cout << name;
}

// SLV-50 still excludes general pointer equality.
// rules: STN-170, SLV-50
// expect: stone: not silver: cannot translate to C: pointer comparison
bool same() {
  const char* p = __func__;
  return p == __func__;
}

// rules: STN-170
// expect: not-stone: inserts a value of type
void extension() { std::cout << __PRETTY_FUNCTION__; }
