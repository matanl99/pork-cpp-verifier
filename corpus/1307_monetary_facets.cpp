// std-trust: builtin
#include <iomanip>
#include <locale>
#include <sstream>

using Money = std::moneypunct<char>;

struct Fixed : Money {
  // rules: STN-7
  // expect: stone
  int do_frac_digits() const override { return 2; }
};

struct Domestic : std::moneypunct_byname<char> {
  // rules: STN-7
  // expect: not-stone: moneypunct_byname
  Domestic() : std::moneypunct_byname<char>("C") {}
};

struct External : std::moneypunct_byname<char> {
  // rules: STN-7
  // expect: not-stone: moneypunct_byname
  External() : std::moneypunct_byname<char>("C", 1) {}
};

int visits;

struct Counting : std::moneypunct_byname<char> {
  // rules: STN-7
  // expect: not-stone: moneypunct_byname
  Counting() : std::moneypunct_byname<char>("C") {}
  // rules: STN-7, STN-22
  // expect: not-stone
  int do_frac_digits() const override { return ++visits; }
};

struct FromName : std::moneypunct_byname<char> {
  // rules: STN-7
  // expect: not-stone: moneypunct_byname
  explicit FromName(const char* name) : std::moneypunct_byname<char>(name) {}
};

struct Missing : std::moneypunct_byname<char> {
  // rules: STN-7
  // expect: not-stone: moneypunct_byname
  Missing() : std::moneypunct_byname<char>("unknown-locale") {}
};

// rules: STN-7, STN-170
// expect: not-stone
char installed() {
  std::locale loc(std::locale::classic(), new Domestic);
  return std::use_facet<Money>(loc).decimal_point();
}

// rules: STN-7, STN-170
// expect: not-stone
char caller_owned() {
  External facet;
  std::locale loc(std::locale::classic(), &facet);
  return std::use_facet<Money>(loc).decimal_point();
}

// rules: STN-7, STN-170
// expect: not-stone
char expired() {
  const auto& facet = std::use_facet<Money>(
      std::locale(std::locale::classic(), new Domestic));
  return facet.decimal_point();
}

// rules: STN-7, STN-170
// expect: not-stone
char replaced() {
  std::locale loc(std::locale::classic(), new Domestic);
  const auto& old = std::use_facet<Money>(loc);
  loc = std::locale(loc, new Domestic);
  return old.decimal_point();
}

// rules: STN-7, STN-170
// expect: not-stone
void format() {
  std::ostringstream stream;
  stream.imbue(std::locale(std::locale::classic(), new Counting));
  stream << std::put_money(19.0L);
}
