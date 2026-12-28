// STN-17: loans in an array field go along with the implicit trivial
// assignment of their class (the __builtin_memcpy clang writes for the
// array is the assignment itself).

// std-trust: builtin

#include <string>
#include <string_view>

struct Views {
  std::string_view v[2];
  int n;
};

// rules: STN-17
// expect: not-stone: loans: returns a loan of 's[*]', which does not outlive the function
Views copy_escapes() {
  std::string s = "abc";
  Views a{{s, s}, 1};
  Views b{};
  b = a;
  return b;
}
