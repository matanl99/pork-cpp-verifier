// STN-187: a read that only one path guards is rejected: after `argc > 1 ||
// argc == 0` argc may be 0.

// std-trust: builtin

#include <iostream>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char* argv[]) {
  if (argc > 1 || argc == 0) std::cout << argv[1] << "\n";
  return 0;
}
