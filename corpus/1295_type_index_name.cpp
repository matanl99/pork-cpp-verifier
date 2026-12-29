// std-trust: builtin
#include <iostream>
#include <typeindex>

// rules: STN-170, STN-212
// expect: stone: assuming output std::cout, std::type_index
void label() { std::cout << std::type_index(typeid(double)).name(); }

// rules: STN-170, STN-212
// expect: stone: assuming output std::cout, std::type_index
void stream_type() {
  const char* text = std::type_index{typeid(std::cerr)}.name();
  std::cout << text;
}

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 'text'
void print_label(const char* text) { std::cout << text; }

// rules: STN-170, STN-212
// expect: stone: assuming output std::cout, std::type_index
void pass_label() { print_label(std::type_index(typeid(int)).name()); }

struct Base {
  // rules: STN-212
  // expect: stone
  virtual ~Base() = default;
};

// rules: STN-170, STN-212
// expect: stone: assuming output std::cout, std::type_index
void dynamic_type(const Base& b) { std::cout << std::type_index(typeid(b)).name(); }

extern Base global_base;

// rules: STN-22, STN-212
// expect: not-stone: uses variable 'global_base' with static storage
void check_operand() { std::cout << std::type_index(typeid(global_base)).name(); }

// rules: STN-212
// expect: not-stone
void other_query() { std::cout << std::type_index(typeid(int)).hash_code(); }

// rules: STN-18, STN-212
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
char subscript() { return std::type_index(typeid(double)).name()[0]; }

// rules: STN-212
// expect: not-stone: local variable 'index' has type
void stored() {
  const std::type_index index(typeid(int));
  std::cout << index.name();
}

namespace app {
struct type_index {
  const char* name() const;
};

// rules: STN-170
// expect: not-stone: inserts a value of type
void unrelated_index() { std::cout << type_index{}.name(); }
}
