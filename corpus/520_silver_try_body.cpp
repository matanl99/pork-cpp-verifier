// pork-args: --silver
//
// SLV-43, STN-175: Silver translates a try block with its handlers. A throw
// statement in the body and a std call that throws (at, cyl_bessel_j) jump
// to a handler that catches the exception (its class or a base, or
// catch (...)); without one the throw is a check that it cannot be reached.
// A throw in a called function or a lambda stays such a check. A handler is
// checked where it is entered and need not be reached (SLV-52).
// std-trust: builtin
#include <cmath>
#include <map>
#include <stdexcept>
#include <vector>

// rules: SLV-43
// expect: silver: assuming
double wave(double x) {
  if (!(x >= 0.0)) return 0.0;
  try {
    return std::cyl_bessel_j(0.0, x);
  } catch (std::domain_error const&) {
    return -1.0;
  }
}

// rules: SLV-43
// expect: silver: assuming
double wave_caught(double x) {
  try {
    return std::cyl_bessel_j(0.0, x);
  } catch (std::domain_error const&) {
    return 0.0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int slot(const std::vector<int>& slots, std::size_t i) {
  try {
    return slots.at(i);
  } catch (std::out_of_range const&) {
    return -1;
  }
}

// A handler for a base class catches it too.
// rules: SLV-43
// expect: silver: assuming
int slot_or_logic(const std::vector<int>& slots, std::size_t i) {
  try {
    return slots.at(i) % 100;
  } catch (std::logic_error const&) {
    return -1;
  }
}

// rules: SLV-43
// expect: stone: not silver: precondition of 'std::vector::at': index < size()
int slot_wrong_handler(const std::vector<int>& slots, std::size_t i) {
  try {
    return slots.at(i);
  } catch (std::domain_error const&) {
    return -1;
  }
}

// rules: SLV-43
// expect: silver: assuming
int score_of(const std::map<int, int>& scores, int key) {
  try {
    return scores.at(key);
  } catch (std::out_of_range const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int first_slots(const std::vector<int>& slots) {
  int sum = 0;
  for (std::size_t i = 0; i < 20; ++i) {
    try {
      sum = sum % 1000 + slots.at(i) % 10;
    } catch (std::out_of_range const&) {
      break;
    }
  }
  return sum;
}

// rules: SLV-43
// expect: silver: assuming
int checked_level(int level) {
  try {
    if (level < 0) throw std::invalid_argument("negative level");
    return level;
  } catch (std::invalid_argument const&) {
    return 0;
  }
}

// The handler is checked where it is entered.
// rules: SLV-43
// expect: stone: not silver: division by zero
int share_or_split(int level, int parts) {
  try {
    if (level < 0) throw std::invalid_argument("negative level");
    return level;
  } catch (...) {
    return 100 / parts;
  }
}

// rules: SLV-43
// expect: stone: not silver: throw std::invalid_argument is reachable
static int positive(int x) {
  if (x < 0) throw std::invalid_argument("negative");
  return x;
}

// A throw in a called function stays a check; the handler catches it, so
// it is a form Silver does not handle yet, not an error.
// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'positive' that a handler in this function catches yet
int positive_or_zero(int x) {
  try {
    return positive(x);
  } catch (std::invalid_argument const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int clamped_positive(int x) {
  if (x < 0) return 0;
  try {
    return positive(x);
  } catch (std::invalid_argument const&) {
    return 0;
  }
}

// The lambda's at() throws std::out_of_range, which the handler around the
// call catches: the form Silver does not handle yet, not an error.
// rules: SLV-43
// expect: stone: not silver (not supported yet): Silver does not handle a throw in 'slot_by_lambda(const std::vector<int> &, std::size_t)::(lambda)::operator()' that a handler in this function catches yet
int slot_by_lambda(const std::vector<int>& slots, std::size_t i) {
  try {
    auto get = [&slots](std::size_t k) { return slots.at(k); };
    return get(i);
  } catch (std::out_of_range const&) {
    return -1;
  }
}

// A division by zero is not an exception (unsigned: no other error, so every
// prover finds the same one).
// rules: SLV-43
// expect: stone: not silver: division by zero
unsigned ratio(unsigned a, unsigned b) {
  try {
    return a / b;
  } catch (...) {
    return 0;
  }
}

// A function-try-block (STN-175) is a try block around the body: at()
// leaves for its handler, which sees the parameters.
// rules: SLV-43, STN-175
// expect: silver: assuming
int element_or(const std::vector<int>& v, std::size_t i, int fallback) try {
  return v.at(i);
} catch (const std::out_of_range&) {
  return fallback;
}

// rules: SLV-43, STN-175
// expect: stone: not silver: division by zero
int element_ratio(const std::vector<int>& v, int d) try {
  return v.at(0) % 2 + 10 / d;
} catch (...) {
  return 0;
}
