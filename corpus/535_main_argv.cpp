// STN-187: main(int argc, char** argv) whose only use of argc and argv is
// `std::vector<std::string> args(argv, argv + argc);` at the top of its body.
// [basic.start.main]/2 makes argv[0..argc) null-terminated strings, so the
// copy is defined; the vector owns its text and borrows nothing from argv.
// The verdict carries `input argv`. A char** parameter of another function is
// still rejected (STN-12).
// std-trust: builtin
#include <iostream>
#include <string>
#include <vector>

// rules: STN-12
// expect: not-stone: parameter 'argv' has type char **
int not_main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  return static_cast<int>(args.size());
}

// rules: STN-187
// expect: stone: assuming input argv
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  if (args.size() < 2) {
    std::cerr << "usage: prog <name>\n";
    return 1;
  }
  std::cout << args[1] << '\n';
  return 0;
}
