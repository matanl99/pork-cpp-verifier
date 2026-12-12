// STN-187: a lambda that captures argc or argv is another use, rejected.
// std-trust: builtin
#include <string>
#include <vector>

// rules: STN-187
// expect: not-stone: main's argc and argv may only be copied
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  auto count = [&] { return argc; };
  return count() + static_cast<int>(args.size());
}
