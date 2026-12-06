// STN-29 (d): en strängliteral till std::unexpected. `std::unexpected("text")`
// ger std::unexpected<const char*>, en pekare till literalens statiska text;
// `std::unexpected<std::string>("text")` en egen kopia. Felvärdet i
// std::expected<T, std::string> blir en kopia av texten.
// std-trust: builtin

#include <expected>
#include <stdexcept>
#include <string>
#include <string_view>

// rules: STN-29
// expect: stone: assuming std::expected::expected, std::unexpected::unexpected
std::expected<int, std::string> checked(int x) {
  if (x < 0) return std::unexpected("negative value");
  return x;
}

// rules: STN-29
// expect: stone: assuming std::expected::expected, std::unexpected::unexpected
std::expected<int, std::string> typed(int x) {
  if (x < 0) return std::unexpected<std::string>("negative value");
  return x;
}

// Pekaren pekar på statisk data: den lever längre än funktionen.
// rules: STN-29
// expect: stone: assuming std::expected::expected, std::unexpected::unexpected
std::expected<int, const char*> as_pointer(int x) {
  if (x < 0) return std::unexpected("negative value");
  return x;
}

// rules: STN-83
// expect: stone: assuming
int length_of(const std::string& s) {
  if (s.empty()) throw std::invalid_argument("empty");
  return static_cast<int>(s.size());
}

// rules: STN-29, STN-175
// expect: stone: assuming
std::expected<int, std::string> in_handler(const std::string& s) {
  try {
    return length_of(s);
  } catch (const std::exception& e) {
    return std::unexpected("not a number: " + std::string(e.what()));
  }
}

// En vy är ingen kopia och ingen pekare till char: underkänns som förut.
// rules: STN-29
// expect: not-stone: expression of type const char[6] (StringLiteral)
std::expected<int, std::string_view> as_view(int x) {
  if (x < 0) return std::unexpected<std::string_view>("small");
  return x;
}

// En bred literal är inte en vanlig strängliteral.
// rules: STN-29
// expect: not-stone: expression of type const wchar_t[6] (StringLiteral)
std::expected<int, std::wstring> wide(int x) {
  if (x < 0) return std::unexpected<std::wstring>(L"small");
  return x;
}

// En lokal array är inte statisk text.
// rules: STN-29
// expect: not-stone
std::expected<int, const char*> local_array(int x) {
  char buf[4] = {'a', 'b', 'c', '\0'};
  if (x < 0) return std::unexpected(buf);
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"checked", [] { return (checked(-1).error() == "negative value" && *checked(2) == 2) ? 0 : 1; }},
    {"typed", [] { return typed(-1).error() == "negative value" ? 0 : 1; }},
    {"as_pointer", [] { return std::string(as_pointer(-1).error()) == "negative value" ? 0 : 1; }},
    {"in_handler", [] { return (*in_handler("abc") == 3 && in_handler("").error() == "not a number: empty") ? 0 : 1; }})
#endif
