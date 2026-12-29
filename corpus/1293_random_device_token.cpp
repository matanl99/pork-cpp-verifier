// std-trust: builtin
#include <random>
#include <string>
#include <string_view>

// The device consumes the literal token during construction.
// rules: STN-171, STN-93
// expect: stone: assuming input std::random_device
unsigned draw() {
  std::random_device source("default");
  return source();
}

// rules: STN-171, STN-93
// expect: stone: assuming input std::random_device
unsigned braced() {
  std::random_device source{"default"};
  unsigned x = source();
  return x;
}

// rules: STN-171
// expect: not-stone: token that is not a literal
unsigned dynamic_token(const std::string& token) {
  std::random_device source(token);
  return source();
}

// rules: STN-171
// expect: not-stone
unsigned explicit_length(unsigned length) {
  std::random_device source(std::string{"abc", length});
  return source();
}

// A view really does retain a loan of its source.
// rules: STN-93
// expect: not-stone
char borrowed() {
  std::string_view view = std::string("abc");
  return view.front();
}
