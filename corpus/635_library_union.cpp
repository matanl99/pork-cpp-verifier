// A library type that holds a union inside it, out of the program's sight
// (std::streampos is std::fpos<__mbstate_t>, and __mbstate_t holds a
// union): the reason names the library type and the union first, and the
// way there after it.
// std-trust: builtin
#include <cwchar>
#include <fstream>
#include <string>
#include <vector>

// rules: STN-2
// expect: not-stone: local variable 'size' has type pos_type (std::fpos<__mbstate_t>, which holds a union (not supported in Stone; inside it: template argument __mbstate_t of std::fpos<__mbstate_t>, field '__value' of __mbstate_t))
long size_of(const std::string& name) {
  std::ifstream in(name, std::ios::binary | std::ios::ate);
  auto size = in.tellg();
  return size;
}

// rules: STN-2
// expect: not-stone: return type std::streampos (std::fpos<__mbstate_t>, which holds a union
std::streampos start() { return std::streampos(0); }

// rules: STN-2
// expect: not-stone: has type std::mbstate_t (__mbstate_t, which holds a union (not supported in Stone; inside it: field '__value' of __mbstate_t))
int state() {
  std::mbstate_t s{};
  (void)s;
  return 0;
}

// The program's own union is judged by STN-268, with its own reason.
union Bits {
  int i;
  int* p;
};

// rules: STN-2, STN-268
// expect: not-stone: (member 'p' of Bits is a pointer (STN-268; std::variant holds such alternatives))
int bits(Bits b) { return b.i; }

