// toupper is trusted like tolower (STN-4): glibc looks up its table only for
// -128 <= c < 256. The classification functions index the table without that
// check (isalpha(1000) reads outside it) and are not trusted.
// std-trust: builtin
#include <cctype>
#include <string>

// rules: STN-4
// expect: stone: assuming std::toupper
int upper(int c) { return std::toupper(c) + toupper(c); }

// rules: STN-4
// expect: stone: assuming
void shout(std::string& s) {
  for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
}

// rules: STN-4
// expect: not-stone: calls 'isalpha' with no definition
bool letter(int c) { return std::isalpha(c) != 0; }
