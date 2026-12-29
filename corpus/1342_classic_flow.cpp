// pork-args: --no-warnings
// std-trust: builtin
#include <locale>
#include <string>
#include <pork/annotations.hpp>

// rules: BRZ-2, STN-170
// expect: bronze
bool equality() {
  PORK_DEPENDS_RESULT();
  auto a = std::locale::classic();
  const std::locale b(a);
  return a == b;
}

// rules: BRZ-2, STN-170
// expect: bronze: assuming
std::string named_copy() {
  PORK_DEPENDS_RESULT();
  const auto loc = std::locale::classic();
  return loc.name();
}

// rules: BRZ-2, STN-170
// expect: bronze
bool temporary() {
  PORK_DEPENDS_RESULT();
  return std::locale(std::locale::classic()) == std::locale::classic();
}

// rules: BRZ-2, STN-170
// expect: bronze: assuming
bool compare(const std::string& text) {
  PORK_DEPENDS_RESULT(text);
  return std::locale::classic().name() == text;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on text
// expect-violation
bool hidden(const std::string& text) {
  PORK_DEPENDS_RESULT();
  const std::locale loc(std::locale::classic());
  return loc.name() == text;
}

// rules: STN-170
// expect: not-stone
std::string global_locale() { return std::locale().name(); }

// rules: STN-170
// expect: not-stone
bool from_name() { return std::locale("C") == std::locale::classic(); }
