// STN-187: the false edge of `argc > 1 && ...` includes argc <= 1, so a
// read of argv[1] after it is rejected.

// std-trust: builtin

#include <iostream>
#include <string>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char* argv[]) {
  if (argc > 1 && std::string(argv[1]).empty()) return 0;
  std::cout << argv[1] << "\n";
  return 0;
}
