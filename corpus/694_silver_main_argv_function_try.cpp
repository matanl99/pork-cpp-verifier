// pork-args: --silver --vector-bound 3 --vector-growth=0
//
// SLV-151 with a function-try-block (STN-175): the const copy at the top of
// the try block is main's input.
// std-trust: builtin

#include <stdexcept>
#include <string>
#include <vector>

// rules: STN-175, STN-187, SLV-151
// expect: silver: assuming
int main(int argc, char* argv[]) try {
  const std::vector<std::string> args(argv, argv + argc);
  if (args.size() < 2) return 2;
  return args.at(1).empty() ? 1 : 0;
} catch (const std::out_of_range&) {
  return 3;
}
