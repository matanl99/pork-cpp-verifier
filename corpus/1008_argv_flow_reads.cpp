// STN-187: argv[k] where the flow shows k < argc: an optional argument with
// a default, every argument in a loop, a guard in `&&`; copied into a
// std::string or printed with <<.

// std-trust: builtin

#include <iostream>
#include <string>

// rules: STN-187
// expect: stone: assuming input argv
int main(int argc, char* argv[]) {
  std::string name = "world";
  if (argc > 1) name = std::string(argv[1]);
  bool verbose = argc > 2 && std::string(argv[2]) == "-v";
  for (int i = 1; i < argc; ++i) std::cout << argv[i] << "\n";
  if (verbose) std::cout << "hello, " << name << "\n";
  return 0;
}
