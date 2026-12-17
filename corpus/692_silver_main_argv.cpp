// pork-args: --silver --vector-bound 3 --vector-growth=0
//
// SLV-151: main with its arguments copied as STN-187 allows is proved for
// any arguments within the bound: the copy is main's input, as a
// std::vector<std::string> parameter by value is of another function.
// std-trust: builtin

#include <cstddef>
#include <string>
#include <vector>

// rules: SLV-151
// expect: silver: assuming
std::size_t name_length(const std::vector<std::string>& args) { return args.size() > 1 ? args[1].size() : 0; }

// rules: STN-187, SLV-151
// expect: silver: assuming input argv
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  if (args.size() < 2) return 2;
  return name_length(args) > 2 ? 1 : 0;
}
