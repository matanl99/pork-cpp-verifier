// toupper is trusted like tolower (STN-4), and so are the classification
// functions: their argument shall be EOF or an unsigned char value, an index
// precondition like v[i], which is Silver's.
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
// expect: stone: assuming std::isalpha, std::isdigit
bool letter_or_digit(int c) { return std::isalpha(c) != 0 || isdigit(c) != 0; }

// A user function of the same name is the program's own code.
namespace mine {
int count = 0;
// rules: STN-4
// expect: not-stone: uses variable 'mine::count' with static storage
bool isalpha(int c) {
  ++count;
  return c > 0;
}
}  // namespace mine

// rules: STN-4
// expect: not-stone: calls non-stone 'mine::isalpha'
bool own_letter(int c) { return mine::isalpha(c); }
