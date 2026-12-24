// STN-21, STN-37: value() och error() på ett icke-const std::expected ändrar
// inget (summaries/std.txt; clang märker inte expected som [[gsl::Owner]]),
// och ett anrop som hela returvärdet eller hela initieraren får ändra sina
// argument också när resultatet kopieras (`return r.error();`). Från
// en granskning. Varje form har ett
// motstycke som underkänns.
#include <expected>
#include <string>

std::expected<int, std::string> parse(int x);

struct Box {
  std::string s;
  // rules: STN-1
  // expect: stone: assuming
  std::string& get() { return s; }
};

// rules: STN-21, STN-37
// expect: stone: assuming
std::string message(int x) {
  auto r = parse(x);
  if (!r.has_value()) return "fel: " + r.error();
  return "ok";
}

// rules: STN-21, STN-37
// expect: stone: assuming
int twice(int x) {
  auto r = parse(x);
  if (!r.has_value()) return 0;
  return r.value() * 2;
}

// rules: STN-21
// expect: stone: assuming
std::string error_whole(int x) {
  auto r = parse(x);
  if (r.has_value()) return "ok";
  return r.error();
}

// Hela returvärdet, kopierat: get() får ändra b.
// rules: STN-21
// expect: stone: assuming
std::string whole_copy(Box b) {
  return b.get();
}

// Hela initieraren, kopierad.
// rules: STN-21
// expect: stone: assuming
std::string whole_init(Box b) {
  const std::string r = b.get();
  return r;
}

// Inte hela, men anropet är ett värdeargument till operator+ och det andra
// argumentet en literal: get() körs klart före operator+ (STN-145).
// rules: STN-21, STN-145
// expect: stone: assuming
std::string part_of_plus(Box b) {
  return b.get() + "!";
}

// Två anrop som ändrar b i samma `+`.
// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'Box::get' modifies its arguments
std::string twice_in_plus(Box b) {
  return b.get() + b.get();
}

// Referensen in i r lever kvar när r skrivs över.
// rules: STN-62
// expect: not-stone: loans: changes 'r' while 'v' borrows 'r[*]' and is used later
int dangling(int x) {
  auto r = parse(x);
  if (!r) return 0;
  const int& v = r.value();
  r = parse(x + 1);
  return v;
}

// rules: STN-62
// expect: not-stone: returns a reference to 'r', which does not outlive the call
const int& escape(int x) {
  auto r = parse(x);
  return r.value();
}
