// STN-187: more branches the flow reads a bound on argc from: the false
// edge of `==` (argc >= 0), `!`, a cast of argc that keeps its value, and
// a branch on an || whose left operand decided it.

// std-trust: builtin

#include <iostream>
#include <string>

// rules: STN-187
// expect: stone: assuming input argv
int main(int argc, char* argv[]) {
  if (argc == 0) return 1;
  std::cout << argv[0] << "\n";
  if (!(argc >= 2)) return 2;
  if (static_cast<unsigned>(argc) > 2u) std::cout << argv[2] << "\n";
  if (argc < 2 || std::string(argv[1]) == "-h") return 0;
  std::cout << argv[1] << "\n";
  return 0;
}
