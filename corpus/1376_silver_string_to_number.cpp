// pork-args: --silver
//
// SLV-169: std::stoi and the other string-to-number functions give any
// value of their type, or throw std::invalid_argument (no number, always
// for empty text) or std::out_of_range (does not fit). A throw no handler
// catches is a run-time error.

// std-trust: builtin
#include <stdexcept>
#include <string>

// rules: SLV-169
// expect: stone: not silver (error): std::stoi throws std::invalid_argument
int parse(const std::string& s) { return std::stoi(s); }

// rules: SLV-169
// expect: silver: std::string size <= 16
int parse_or(const std::string& s, int fallback) {
  try {
    return std::stoi(s);
  } catch (const std::invalid_argument&) {
    return fallback;
  } catch (const std::out_of_range&) {
    return fallback;
  }
}

// rules: SLV-169
// expect: silver: std::string size <= 16
long parse_hex(const std::string& s) {
  try {
    return std::stol(s, nullptr, 16);
  } catch (const std::logic_error&) {
    return 0;
  }
}

// The base must be 0 or 2 to 36.
// rules: SLV-169
// expect: stone: not silver (error): precondition of 'std::stol': base == 0 || (2 <= base && base <= 36)
long parse_in(const std::string& s, int base) {
  try {
    return std::stol(s, nullptr, base);
  } catch (const std::logic_error&) {
    return 0;
  }
}

// rules: SLV-169
// expect: silver: std::string size <= 16
long parse_in_checked(const std::string& s, int base) {
  if (base != 0 && (base < 2 || base > 36)) return 0;
  try {
    return std::stol(s, nullptr, base);
  } catch (const std::logic_error&) {
    return 0;
  }
}

// The value is any int: dividing by it needs a test.
// rules: SLV-169
// expect: stone: not silver (error): division by zero
int share(const std::string& s) {
  try {
    return 1000 / std::stoi(s);
  } catch (const std::exception&) {
    return 0;
  }
}

// pos gets 1 to s.size(): the difference does not wrap, and is below the size.
// rules: SLV-169
// expect: silver: std::string size <= 16
unsigned long rest(const std::string& s) {
  std::size_t used = 0;
  try {
    (void)std::stoul(s, &used);
  } catch (const std::logic_error&) {
    return 0;
  }
  return 100 / (s.size() - (s.size() - used));
}

// Empty text never converts.
// rules: SLV-169
// expect: silver: assuming
int empty_text() {
  try {
    return 10 / (std::stoi(std::string()) - std::stoi(std::string()));
  } catch (const std::invalid_argument&) {
    return 1;
  }
}

// rules: SLV-169
// expect: silver: std::string size <= 16
double ratio(const std::string& s) {
  try {
    return std::stod(s);
  } catch (const std::exception&) {
    return 0.0;
  }
}
