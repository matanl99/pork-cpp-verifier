// std-trust: builtin
// [variant.hash]: std::hash<std::variant<Ts...>> hashes the index and the
// active alternative with std::hash of its type. It is trusted when every
// alternative is a scalar, std::monostate or a std::basic_string of std,
// whatever helper the library inherits the call operator from (STN-171).
#include <cstddef>
#include <functional>
#include <string>
#include <variant>

using Token = std::variant<long, std::string>;

// rules: STN-171
// expect: stone: assuming std::hash
std::size_t token_hash(const Token& t) { return std::hash<Token>{}(t); }

// The same type twice: the index tells the alternatives apart.
// rules: STN-171
// expect: stone: assuming std::hash
std::size_t twin_hash(const std::variant<int, int>& t) { return std::hash<std::variant<int, int>>{}(t); }

// A named hasher object, a wide string and a char.
// rules: STN-171
// expect: stone: assuming std::hash
std::size_t mixed_hash(const std::variant<double, std::wstring, char>& t) {
  const std::hash<std::variant<double, std::wstring, char>> hasher;
  return hasher(t);
}

// std::monostate has std's own hash.
// rules: STN-171
// expect: stone: assuming std::hash
std::size_t maybe_hash(const std::variant<std::monostate, unsigned>& t) {
  return std::hash<std::variant<std::monostate, unsigned>>{}(t);
}

// An enum is a scalar.
enum class Colour { red, green };

// rules: STN-171
// expect: stone: assuming std::hash
std::size_t colour_hash(const std::variant<Colour, bool>& t) {
  return std::hash<std::variant<Colour, bool>>{}(t);
}

// After an assignment the other alternative is active.
// rules: STN-171
// expect: stone: assuming std::hash
std::size_t reassigned_hash(Token t) {
  t = 4L;
  return std::hash<Token>{}(t);
}

// The program's own std::hash of an alternative is code the trust does not
// cover.
struct Ticket {
  int number;
};

template <>
struct std::hash<Ticket> {
  // rules: STN-171
  // expect: stone
  std::size_t operator()(const Ticket& t) const { return static_cast<std::size_t>(t.number); }
};

// rules: STN-171
// expect: not-stone: (std::hash of a std::variant is trusted for alternatives that are scalars, std::monostate or strings only)
std::size_t ticket_hash(const std::variant<int, Ticket>& t) { return std::hash<std::variant<int, Ticket>>{}(t); }

// A nested variant is not one of those alternatives.
// rules: STN-171
// expect: not-stone: (std::hash of a std::variant is trusted for alternatives that are scalars, std::monostate or strings only)
std::size_t nested_hash(const std::variant<int, std::variant<int, long>>& t) {
  return std::hash<std::variant<int, std::variant<int, long>>>{}(t);
}
