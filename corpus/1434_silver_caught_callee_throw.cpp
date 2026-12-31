// pork-args: --silver
// SLV-43: a throw in a called function that a handler around every call
// that reaches it catches is a form Silver does not handle yet, not an
// error of the caller. A throw that some call reaches without such a
// handler stays an error.
#include <stdexcept>

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int thrower(int a) {
  if (a < 0) throw std::out_of_range("negative");
  return a;
}

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int middle(int a) {
  int r = thrower(a);
  return r;
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'thrower' that a handler in this function catches yet
int catch_all(int a) {
  try {
    return thrower(a);
  } catch (...) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'thrower' that a handler in this function catches yet
int catch_base_deep(int a) {
  try {
    return middle(a);
  } catch (const std::exception&) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int catch_other_type(int a) {
  try {
    return middle(a);
  } catch (const std::invalid_argument&) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int also_unguarded(int a) {
  int r = 0;
  try {
    r = thrower(a);
  } catch (...) {
    r = -1;
  }
  int s = middle(a);
  return r < s ? r : s;
}

// Its own throw stays an error, even where a recursive call reaches it
// inside a handler's try block.
// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int recursive(int a) {
  if (a > 100) throw std::out_of_range("large");
  if (a != 1) return 0;
  try {
    return recursive(0);
  } catch (...) {
    return -1;
  }
}

// A throw that leaves a noexcept function calls std::terminate: no
// handler of the caller runs, so it stays an error, whether the callee or
// a function between is noexcept.
// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int nothrow_thrower(int a) noexcept {
  if (a < 0) throw std::out_of_range("negative");
  return a;
}

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int via_noexcept(int a) noexcept {
  return thrower(a);
}

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int caught_noexcept_callee(int a) {
  try {
    return nothrow_thrower(a);
  } catch (...) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int caught_noexcept_between(int a) {
  try {
    return via_noexcept(a);
  } catch (...) {
    return -1;
  }
}

// The same thrower reached directly and through a noexcept function: an
// error.
// rules: SLV-43
// expect: stone: not silver (error): throw std::out_of_range is reachable
int caught_both_ways(int a) {
  try {
    int r = thrower(a);
    int s = via_noexcept(a);
    return r < s ? r : s;
  } catch (...) {
    return -1;
  }
}
