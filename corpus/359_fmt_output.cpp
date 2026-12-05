// STN-170: fmt::format, fmt::print och fmt::println (fmtlib), betrodda i
// trust-filen, med samma krav som std::format: en literal som formatsträng,
// argument som fmt formaterar själv och stdout/stderr som enda FILE*.
// pork-args: --no-warnings
#define FMT_HEADER_ONLY
#include <fmt/format.h>

#include <cstdio>
#include <string>
#include <vector>

// rules: STN-170
// expect: stone: assuming output fmt::print
int area(int w, int h) {
  fmt::print("area {}x{}\n", w, h);
  return w * h;
}

// rules: STN-170
// expect: stone: assuming fmt::format
std::string describe(const std::string& n, int a) { return fmt::format("{} ({})", n, a); }

// rules: STN-170
// expect: stone: assuming output fmt::println
void warn(const std::string& what) { fmt::println(stderr, "warning: {}", what); }

// --- underkänns ---

// rules: STN-170
// expect: not-stone: 'fmt::format' without a literal format string (STN-170)
std::string runtime_format(const std::string& f, int v) { return fmt::format(fmt::runtime(f), v); }

// rules: STN-170
// expect: not-stone: argument 2 of 'fmt::print' has type const char * (STN-170
void c_string(const char* s) { fmt::print("{}\n", s); }

// rules: STN-170
// expect: not-stone: loans: changes 'v' while 'r' borrows
std::string dangling(std::vector<std::string>& v) {
  const std::string& r = v[0];
  v.push_back("x");
  return fmt::format("{}", r);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"area", [] { return area(2, 3) == 6 ? 0 : 1; }},
    {"describe", [] { return describe("Ada", 36) == "Ada (36)" ? 0 : 1; }},
    {"warn", [] { warn("w"); return 0; }},
    {"dangling", [] { std::vector<std::string> v{"a string that is long enough to live on the heap"}; return dangling(v).empty() ? 1 : 0; }})
#endif
