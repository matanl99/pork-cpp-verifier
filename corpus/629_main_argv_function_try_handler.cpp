// STN-187, STN-175: a handler of main's function-try-block sees argc and
// argv, but they may only be used in the copy.
// std-trust: builtin
#include <string>
#include <vector>

// rules: STN-187, STN-175
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) try {
  std::vector<std::string> args(argv, argv + argc);
  return static_cast<int>(args.size());
} catch (...) {
  return argc;
}
