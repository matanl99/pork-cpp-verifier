// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
#include <cassert>
#include <iostream>
#include <string_view>
#include <typeindex>

// rules: STN-212, SLV-45
// expect: silver: assuming output std::cout, std::type_index name of size <= 16, std::type_index
void label() { std::cout << std::type_index(typeid(double)).name(); }

// rules: STN-212, SLV-45
// expect: silver: assuming output std::cout, std::type_index name of size <= 16, std::type_index
void kept() {
  const char* text = std::type_index{typeid(std::cerr)}.name();
  std::cout << text;
}

// rules: SLV-138
// expect: silver: assuming output std::cout
void print_label(const char* text) { std::cout << text; }

// rules: STN-212, SLV-45
// expect: silver: assuming output std::cout, std::type_index name of size <= 16, std::type_index
void forwarded() { print_label(std::type_index(typeid(int)).name()); }

struct Entry {
  // rules: STN-212
  // expect: silver
  virtual ~Entry() = default;
};

// rules: STN-212, SLV-45
// expect: silver: assuming output std::cout, std::type_index name of size <= 16, std::type_index
void dynamic_name(const Entry& e) { std::cout << std::type_index(typeid(e)).name(); }

// Only the glvalue of polymorphic type evaluates the division.
// rules: STN-212, SLV-45
// expect: stone: not silver: division by zero
void choose(const Entry& x, const Entry& y, int d) {
  std::cout << std::type_index(typeid(1 / d ? x : y)).name();
}

// rules: STN-212, SLV-45
// expect: silver: assuming output std::cout, std::type_index name of size <= 16, std::type_index
void unevaluated(int d) { std::cout << std::type_index(typeid(1 / d)).name(); }

// rules: STN-212, SLV-45
// expect: stone: not silver: division by zero
void indirect(const Entry& x, const Entry& y, int d) {
  const char* name = std::type_index(typeid(1 / d ? x : y)).name();
  print_label(name);
}

// The text survives destruction of the index. Its length is unknown.
// rules: STN-212, SLV-45
// expect: stone: not silver (error): assertion
void unknown_length() {
  const char* text = std::type_index(typeid(double)).name();
  assert(std::string_view(text).size() < 5);
}

// rules: STN-212, SLV-45
// expect: stone: not silver (error): assertion
void unknown_name() {
  const char* text = std::type_index(typeid(int)).name();
  assert(std::string_view(text) == "i");
}

// rules: STN-212
// expect: not-stone
char unsupported() { return std::type_index(typeid(int)).name()[0]; }

namespace app {
struct type_index {
  const char* name() const;
};

// rules: STN-170
// expect: not-stone
void lookalike() { std::cout << type_index{}.name(); }
}
