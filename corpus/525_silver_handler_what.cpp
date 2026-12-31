// pork-args: --silver
//
// SLV-43, STN-175: in a handler, e.what() is a valid pointer to text the
// proof knows nothing about: the implementation chooses it. A proof that
// needs its first char to be something fails; one that holds for every char
// goes through. A class of the program that overrides what() would run its
// own code in the handler, and is not translated yet.
// std-trust: builtin
#include <cstddef>
#include <iostream>
#include <stdexcept>
#include <vector>

// rules: SLV-43
// expect: silver: assuming
int report(const std::vector<int>& v, std::size_t i) {
  try {
    return v.at(i);
  } catch (const std::out_of_range& ex) {
    std::cerr << "index: " << ex.what() << '\n';
    return -1;
  }
}

// Holds for every char: a char is at least -128.
// rules: SLV-43
// expect: silver: assuming
int shifted_first(const std::vector<int>& v, std::size_t i) {
  try {
    return v.at(i);
  } catch (const std::logic_error& ex) {
    const char* w = ex.what();
    return 1000 / (*w + 1000);
  }
}

// Holds only for some texts: the proof finds the other.
// rules: SLV-43
// expect: stone: not silver: division by zero
int depends_on_text(const std::vector<int>& v, std::size_t i) {
  try {
    return v.at(i);
  } catch (const std::exception& failure) {
    const char* w = failure.what();
    int d = *w == 'v' ? 0 : 1;
    return 10 / d;
  }
}

struct Loud : std::runtime_error {
  // rules: STN-83
  // expect: stone: not silver:
  explicit Loud(const char* m) : std::runtime_error(m) {}
  // rules: STN-175
  // expect: stone: not silver:
  const char* what() const noexcept override { return "loud"; }
};

// rules: SLV-43
// expect: stone: not silver: Silver does not handle the exception object 'failure' of a handler that may be of a class that overrides what()
int own_text(int x) {
  try {
    if (x < 0) throw Loud("negative");
    return x;
  } catch (const std::exception& failure) {
    std::cerr << "own: " << failure.what() << '\n';
    return 0;
  }
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"report", [] { return report({1, 2}, 5) == -1 ? 0 : 1; }},
               {"shifted_first", [] { return shifted_first({1, 2}, 0) == 1 ? 0 : 1; }},
               {"own_text", [] { return own_text(-1) == 0 ? 0 : 1; }})
#endif
