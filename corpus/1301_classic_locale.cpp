// std-trust: builtin
#include <locale>
#include <sstream>
#include <string>

// rules: STN-170
// expect: stone
bool classic_copy() {
  auto first = std::locale::classic();
  const std::locale second(first);
  return second == first;
}

// rules: STN-170
// expect: stone
bool temporary() {
  return std::locale(std::locale::classic()) == std::locale::classic();
}

// rules: STN-170
// expect: stone: assuming
bool named() {
  const auto loc = std::locale::classic();
  return loc.name() == "C";
}

// rules: STN-170
// expect: stone: assuming
std::string owned() {
  return std::locale(std::locale::classic()).name();
}

// rules: STN-170
// expect: not-stone
std::string reads_global() {
  return std::locale().name();
}

// rules: STN-170
// expect: not-stone
bool may_throw() {
  std::locale loc("missing-locale");
  return loc == std::locale::classic();
}

// rules: STN-170
// expect: not-stone
bool replace_global() {
  auto loc = std::locale::classic();
  std::locale::global(loc);
  return true;
}

struct Punctuation : std::numpunct<char> {
  // rules: STN-170
  // expect: stone
  char do_decimal_point() const override { return '!'; }
};

// rules: STN-170
// expect: not-stone
std::string custom() {
  std::locale loc(std::locale::classic(), new Punctuation);
  return loc.name();
}

// rules: STN-170
// expect: not-stone
char lost_facet() {
  const auto& facet = std::use_facet<std::numpunct<char>>(
      std::locale(std::locale::classic(), new Punctuation));
  return facet.decimal_point();
}

// rules: STN-170
// expect: not-stone
bool imbue_stream() {
  std::ostringstream stream;
  auto loc = std::locale::classic();
  stream.imbue(loc);
  return stream.good();
}

// rules: STN-170
// expect: not-stone
bool changed() {
  auto loc = std::locale::classic();
  loc = std::locale();
  return loc == std::locale::classic();
}

std::locale unknown();

// The object of a static member call is evaluated too.
// rules: STN-170
// expect: not-stone
bool hidden_call() {
  auto loc = unknown().classic();
  return loc == std::locale::classic();
}
