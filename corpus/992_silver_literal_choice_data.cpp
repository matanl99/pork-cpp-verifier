// pork-args: --silver --silver-eva=false --silver-hunt=0 --silver-fuzz-reach=false
// std-trust: builtin
//
// SLV-45: a ?: of char arrays read as a C string is a pointer to the array
// of the branch taken, also nested; the proof sees which one, without the
// steps before cbmc.

#include <cassert>
#include <string>

// rules: SLV-45
// expect: silver: assuming
void picks_branch(bool a) {
  std::string s(a ? "cd" : "ab");
  assert(s[0] == (a ? 'c' : 'a'));
}

// rules: SLV-45
// expect: silver: assuming
void nested_choice(int k) {
  std::string s(k == 0 ? "xy" : (k == 1 ? "pq" : "mn"));
  assert(s.size() == 2u && (k != 1 || s[0] == 'p'));
}

// rules: SLV-45
// expect: stone: not silver (error): assertion
void wrong_branch(bool a) {
  std::string s(a ? "cd" : "ab");
  assert(s[0] == 'c');
}
