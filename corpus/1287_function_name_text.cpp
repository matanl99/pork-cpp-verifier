// std-trust: builtin
#include <iostream>
#include <string_view>

// rules: STN-170
// expect: stone: assuming output std::cout
void identify() { std::cout << __func__ << '\n'; }

struct Report {
  // rules: STN-170
  // expect: stone: assuming output std::cerr
  Report() { std::cerr << __func__; }
};

// rules: STN-170
// expect: stone: assuming output std::cout
void indirect() {
  const char* label = (__func__);
  std::cout << label;
}

// rules: STN-170
// expect: stone: assuming output std::cout; requires C string 's'
void emit(const char* s) { std::cout << s; }

// rules: STN-170
// expect: stone: assuming output std::cout
void forward_name() { emit(__func__); }

// rules: STN-170
// expect: not-stone: inserts a value of type
void other_array() {
  const char label[] = {'x', 'y'};
  std::cout << label;
}

// rules: STN-170
// expect: not-stone: inserts a value of type
void arbitrary_text(std::string_view view) { std::cout << view.data(); }
