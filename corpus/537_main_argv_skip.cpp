// STN-187: argc may be 0, so `argv + 1` may point past the end; only the
// whole range [argv, argv + argc) is copied.
// std-trust: builtin
#include <string>
#include <vector>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  std::vector<std::string> args(argv + 1, argv + argc);
  return static_cast<int>(args.size());
}
