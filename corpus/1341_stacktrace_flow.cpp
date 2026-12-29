// pork-args: --no-warnings
// std-trust: builtin
#include <pork/annotations.hpp>
#include <stacktrace>

// rules: BRZ-2, STN-171
// expect: bronze: assuming input std::stacktrace::current
unsigned live() {
  PORK_DEPENDS_RESULT();
  auto trace = std::stacktrace::current();
  unsigned n = 0;
  for (const auto& entry : trace)
    if (entry) ++n;
  return n;
}

// rules: BRZ-2, STN-171
// expect: bronze: assuming input std::stacktrace::current
unsigned lines(unsigned mask) {
  PORK_DEPENDS_RESULT(mask);
  const auto trace = std::stacktrace::current();
  unsigned bits = 0;
  for (const auto& frame : trace) bits |= frame.source_line() & mask;
  return bits;
}

// Even when the trace can be empty, account for the body.
// rules: BRZ-2
// expect: stone: not bronze: the result depends on mask
// expect-violation
unsigned hidden(unsigned mask) {
  PORK_DEPENDS_RESULT();
  auto trace = std::stacktrace::current();
  unsigned bits = 0;
  for (const auto& frame : trace) bits |= frame.source_line() & mask;
  return bits;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on take
// expect-violation
unsigned branch(bool take) {
  PORK_DEPENDS_RESULT();
  const auto trace = std::stacktrace::current();
  unsigned n = 0;
  for (const auto& entry : trace)
    if (take && entry) ++n;
  return n;
}

// rules: STN-171
// expect: not-stone
unsigned copied() {
  auto trace = std::stacktrace::current();
  unsigned n = 0;
  for (auto frame : trace) n += frame.source_line();
  return n;
}
