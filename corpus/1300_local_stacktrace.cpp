// std-trust: builtin
#include <stacktrace>

// rules: STN-171
// expect: stone: assuming input std::stacktrace::current
unsigned depth() {
  const auto trace = std::stacktrace::current();
  return trace.size();
}

// rules: STN-171
// expect: stone
bool blank() {
  std::stacktrace trace;
  return trace.empty();
}

// rules: STN-171
// expect: stone: assuming input std::stacktrace::current, throws std::out_of_range
unsigned first_line() {
  auto trace = std::stacktrace::current();
  if (trace.empty()) return 0;
  return trace.at(0).source_line();
}

// rules: STN-171, STN-35
// expect: stone: assuming input std::stacktrace::current
unsigned live_entries() {
  auto trace = std::stacktrace::current();
  unsigned count = 0;
  for (const auto& entry : trace) {
    if (entry) ++count;
  }
  return count;
}

// rules: STN-171, STN-35
// expect: stone: assuming input std::stacktrace::current
unsigned maximum_line() {
  const auto trace = std::stacktrace::current();
  unsigned result = 0;
  for (const auto& frame : trace)
    if (frame.source_line() > result) result = frame.source_line();
  return result;
}

// rules: STN-171
// expect: not-stone
unsigned unchecked() {
  auto trace = std::stacktrace::current();
  return trace[0].source_line();
}

// rules: STN-171
// expect: not-stone
unsigned stale() {
  auto trace = std::stacktrace::current();
  auto pos = trace.begin();
  trace = {};
  return pos->source_line();
}

// rules: STN-171
// expect: not-stone
auto expired() {
  auto trace = std::stacktrace::current();
  return trace.begin();
}

// rules: STN-171, STN-35
// expect: not-stone
unsigned change_owner() {
  auto trace = std::stacktrace::current();
  for (const auto& frame : trace) {
    trace = {};
    return frame.source_line();
  }
  return 0;
}

// rules: STN-171, STN-35
// expect: not-stone
const std::stacktrace_entry* escape() {
  auto trace = std::stacktrace::current();
  for (const auto& frame : trace) return &frame;
  return nullptr;
}

template<class T> struct Other : std::allocator<T> {};

// rules: STN-171
// expect: not-stone
bool different_allocator() {
  auto trace = std::basic_stacktrace<Other<std::stacktrace_entry>>::current();
  return trace.empty();
}

// rules: STN-171
// expect: not-stone
unsigned overflow() {
  auto trace = std::stacktrace::current(1, std::size_t(-1));
  return trace.size();
}
