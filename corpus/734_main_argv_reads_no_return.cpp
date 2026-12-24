// STN-187: the flow shows argc > 1 inside `if (argc > 1) { ... }`, so
// argv[1] is a read below argc there.
// std-trust: builtin
#include <string>

// rules: STN-187
// expect: stone: assuming input argv
int main(int argc, char** argv) {
  if (argc > 1) {
    std::string a(argv[1]);
    return a.empty() ? 1 : 0;
  }
  return 2;
}
