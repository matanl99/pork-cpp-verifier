// pork-args: --silver --vector-bound 3 --vector-growth=0
//
// SLV-151: main's copy of its arguments may be empty or short; an index
// that nothing checks is a finding.
// std-trust: builtin

#include <string>
#include <vector>

// rules: STN-187, SLV-151
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
int main(int argc, char** argv) {
  std::vector<std::string> args(argv, argv + argc);
  return args[1].empty() ? 1 : 0;
}
