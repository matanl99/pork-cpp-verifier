// STN-99, STN-14: a static local constant initialized by the library's code
// alone is a constant; one initialized from a parameter, a local or *this
// keeps the value of the first call for every later call (hidden state).
// std-trust: builtin
#include <string>

// rules: STN-99
// expect: stone: assuming
std::size_t separator_width() {
  static const std::string separator = std::string(" | ");
  return separator.size();
}

// rules: STN-14
// expect: not-stone: local variable 'first' has static storage
int first_seen(int input) {
  static const int first = input;
  return first;
}

// rules: STN-14
// expect: not-stone: local variable 'label' has static storage
std::size_t first_label(const std::string& name) {
  static const std::string label = name + ":";
  return label.size();
}

struct Gauge {
  int level = 0;
  // rules: STN-14
  // expect: not-stone: local variable 'start' has static storage
  int first_level() const {
    static const int start = level;
    return start;
  }
};

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"separator_width", [] { return separator_width() == 3 ? 0 : 1; }});
#endif
