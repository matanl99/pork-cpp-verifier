// STN-175: en egen undantagsklass som bara ärver konstruktorn kör ingen egen
// kod: e.what() och destruktorn når bara std:s.

// std-trust: builtin

#include <stdexcept>
#include <string>

struct ParseError : std::runtime_error {
  using std::runtime_error::runtime_error;
};

// rules: STN-83
// expect: stone: assuming std::basic_string::empty, std::basic_string::size, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
int parse(const std::string& s) {
  if (s.empty()) throw std::invalid_argument("tomt");
  return static_cast<int>(s.size());
}

// rules: STN-175
// expect: stone: assuming dispatch std::exception::what, dispatch std::exception::~exception, std::allocator::allocator, std::basic_string::basic_string, std::basic_string::empty, std::basic_string::size, std::to_string, throws std::invalid_argument, type std::allocator, type std::basic_string, type std::char_traits
std::string with_harmless_class(const std::string& s) {
  try {
    return std::to_string(parse(s));
  } catch (const std::exception& e) {
    return e.what();
  }
}
