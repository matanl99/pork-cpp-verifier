// STN-170: std::format, std::print och std::println är betrodda med en
// literal som formatsträng, argument som std formaterar själv och
// stdout/stderr som enda FILE*.

#include <cstdio>
#include <format>
#include <print>
#include <string>
#include <string_view>
#include <vector>

struct Person {
  std::string name;
  int age;
};

// rules: STN-170
// expect: stone: assuming std::format
std::string describe(const Person& p) { return std::format("{} ({})", p.name, p.age); }

// rules: STN-170
// expect: stone: assuming output std::println
int area(int w, int h) {
  std::println("area {}x{}", w, h);
  return w * h;
}

// rules: STN-170
// expect: stone: assuming output std::println
void warn(std::string_view what) { std::println(stderr, "warning: {}", what); }

// rules: STN-170
// expect: stone: assuming output std::print
void scalars(double d, char c, bool b, unsigned u) { std::print(stdout, "{} {} {} {} {}\n", d, c, b, u, "lit"); }

// rules: STN-170
// expect: stone: assuming output std::println, std::basic_string::size, std::format
int caller(const Person& p) { return static_cast<int>(describe(p).size()) + area(2, 3); }

// --- underkänns ---

inline int g_calls = 0;
struct Noisy {
  int v;
};
template <>
struct std::formatter<Noisy> : std::formatter<int> {
  // rules: STN-170
  // expect: not-stone
  auto format(const Noisy& n, std::format_context& ctx) const {
    ++g_calls;
    return std::formatter<int>::format(n.v, ctx);
  }
};

// En egen formatter kör annan kod.
// rules: STN-170
// expect: not-stone: argument 2 of 'std::format' has type const Noisy (STN-170
std::string user_formatter(const Noisy& n) { return std::format("{}", n); }

// En pekare måste peka på en avslutad sträng.
// rules: STN-170
// expect: not-stone: argument 2 of 'std::println' has type const char * (STN-170
void c_string(const char* s) { std::println("{}", s); }

// Ett intervall formateras med elementens formatter.
// rules: STN-170
// expect: not-stone: argument 2 of 'std::format' has type const std::vector<int> (STN-170
std::string range(const std::vector<int>& v) { return std::format("{}", v); }

// En annan FILE* än stdout och stderr.
// rules: STN-170
// expect: not-stone
void to_file(std::FILE* f, int v) { std::println(f, "{}", v); }

// Lånen gäller som vid varje läsning.
// rules: STN-170
// expect: not-stone: loans: changes 'v' while 'r' borrows
std::string dangling(std::vector<std::string>& v) {
  const std::string& r = v[0];
  v.push_back("x");
  return std::format("{}", r);
}

// The same object twice: the arguments are only read (summaries/std.txt).
// rules: STN-170, STN-62
// expect: stone: assuming std::format
std::string twice(int n) { return std::format("{}-{}", n, n); }

// rules: STN-170, STN-62
// expect: stone: assuming output std::println
void name_twice(const Person& p) { std::println("{} {}", p.name, p.name); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"describe", [] { return describe(Person{"Ada", 36}) == "Ada (36)" ? 0 : 1; }},
    {"area", [] { return area(2, 3) == 6 ? 0 : 1; }},
    {"warn", [] { warn("w"); return 0; }},
    {"scalars", [] { scalars(1.5, 'c', true, 7u); return 0; }},
    {"caller", [] { return caller(Person{"Ada", 36}) == 14 ? 0 : 1; }},
    {"twice", [] { return twice(4) == "4-4" ? 0 : 1; }},
    {"name_twice", [] { name_twice(Person{"Ada", 36}); return 0; }},
    {"dangling", [] { std::vector<std::string> v{"a string that is long enough to live on the heap"}; return dangling(v).empty() ? 1 : 0; }})
#endif
