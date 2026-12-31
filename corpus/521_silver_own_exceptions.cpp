// pork-args: --silver
//
// SLV-43, STN-83: Silver with exception classes of the program
// and with messages built at run time. The thrown object is not translated,
// so a throw jumps to a handler only when its construction cannot fail: a
// constructor that inherits a std constructor or only passes its parameters
// on, and arguments that are literals, variables, std::to_string or + of
// strings. Otherwise the throw stays a check. The constructor of an
// exception class is not needed in the proof of a function that only
// throws it.
// std-trust: builtin
#include <stdexcept>
#include <string>

struct DepthError : std::runtime_error {
  int depth;
  // rules: SLV-43
  // expect: stone: not silver: Silver does not handle
  DepthError(const std::string& m, int d) : std::runtime_error(m), depth(d) {}
};

struct WidthError : std::out_of_range {
  using std::out_of_range::out_of_range;
};

struct LoudError : std::runtime_error {
  int ratio;
  // rules: SLV-43
  // expect: stone: not silver: Silver does not handle
  LoudError(int a, int b) : std::runtime_error("loud"), ratio(a / b) {}
};

// rules: SLV-43
// expect: stone: not silver: throw DepthError is reachable
int checked_depth(int depth) {
  if (depth < 0) throw DepthError("negative depth", depth);
  return depth;
}

// rules: SLV-43
// expect: silver: assuming
int safe_depth(int depth) {
  if (depth < 0) return 0;
  return checked_depth(depth);
}

// rules: SLV-43
// expect: silver: assuming
int depth_or_zero(int depth) {
  try {
    if (depth < 0) throw DepthError("negative depth", 1);
    return depth;
  } catch (std::runtime_error const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int width_or_max(int width) {
  try {
    if (width > 80) throw WidthError("too wide");
    return width;
  } catch (WidthError const&) {
    return 80;
  }
}

// rules: SLV-43
// expect: silver: assuming
int width_or_logic(int width) {
  try {
    if (width > 80) throw WidthError("too wide");
    return width;
  } catch (std::logic_error const&) {
    return 80;
  }
}

// rules: SLV-43
// expect: stone: not silver: throw WidthError is reachable
int width_wrong_handler(int width) {
  try {
    if (width > 80) throw WidthError("too wide");
    return width;
  } catch (DepthError const&) {
    return 80;
  }
}

// The constructor divides: the throw stays a check.
// rules: SLV-43
// expect: stone: not silver: throw LoudError is reachable
int loud_or_zero(int width) {
  try {
    if (width > 80) throw LoudError(1, 0);
    return width;
  } catch (LoudError const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int message_or_zero(int width) {
  try {
    if (width < 0) throw std::invalid_argument("negative width " + std::to_string(width));
    return width;
  } catch (std::invalid_argument const&) {
    return 0;
  }
}

// rules: SLV-43
// expect: silver: assuming
int named_or_zero(const std::string& name, int width) {
  try {
    if (width < 0) throw std::runtime_error(name);
    return width;
  } catch (std::runtime_error const&) {
    return 0;
  }
}

// The message divides: the throw stays a check.
// rules: SLV-43
// expect: stone: not silver: throw std::invalid_argument is reachable
int ratio_message(int width, int parts) {
  try {
    if (width < 0) throw std::invalid_argument(std::to_string(width / parts));
    return width;
  } catch (std::invalid_argument const&) {
    return 0;
  }
}
