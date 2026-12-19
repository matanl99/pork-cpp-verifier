// STN-187: the guard shall return on the values it excludes. A read inside
// `if (argc > 1) { ... }` is not the form and is rejected.
// std-trust: builtin
#include <string>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  if (argc > 1) {
    std::string a(argv[1]);
    return a.empty() ? 1 : 0;
  }
  return 2;
}
