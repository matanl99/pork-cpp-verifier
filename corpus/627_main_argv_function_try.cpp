// STN-187, STN-175: with a function-try-block, the copy of the command line
// stands at the top of the try block. The handlers do not use argc or argv.
// std-trust: builtin
#include <exception>
#include <iostream>
#include <string>
#include <vector>

// rules: STN-187, STN-175
// expect: stone: assuming dispatch std::exception::what, dispatch std::exception::~exception, input argv
int main(int argc, char** argv) try {
  std::vector<std::string> args(argv, argv + argc);
  std::cout << args.size() << '\n';
  return 0;
} catch (const std::exception& e) {
  std::cerr << e.what() << '\n';
  return 1;
}
