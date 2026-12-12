// STN-187: any use of argv besides the one copy is rejected, here a direct
// index next to the copy.
// std-trust: builtin
#include <iostream>
#include <string>
#include <vector>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  std::cout << argv[0] << '\n';
  return static_cast<int>(args.size());
}
