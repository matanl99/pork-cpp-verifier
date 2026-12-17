// pork-args: --silver --vector-bound 4 --vector-growth=0
//
// STN-29, SLV-45: an ordinary string literal is an array of const char
// with its terminator ([lex.string]) and static storage, so a view of it
// stays valid after the block it is written in. Silver translates it as one
// constant object per text, and a char array that decays to a `const char*`
// for std (STN-170) as a pointer to its first element. In the proof of a
// function, a char array parameter that the body reads as a C string (Stone
// requires a C string of every caller) has a '\0' somewhere in it; past the
// '\0' its characters are anything.
// std-trust: builtin

#include <cstddef>
#include <string>
#include <string_view>

// A pack of literals compared to a string.
// rules: STN-170, SLV-45
// expect: silver: assuming std::operator==, std::string size <= 4
template <typename... Names> bool one_of(const std::string& word, const Names&... names) {
  return ((word == names) || ...);
}

// rules: STN-170, SLV-45
// expect: silver: assuming std::operator==, std::string size <= 4
bool is_yes(const std::string& word) { return one_of(word, "yes", "y"); }

// A view of a literal, also one chosen in a block.
// rules: STN-29, SLV-45
// expect: silver: assuming
std::size_t greeting_length() { return std::string_view("hey").size(); }

// rules: STN-29, SLV-45
// expect: silver: assuming
std::size_t answer_length(bool yes) {
  std::string_view v;
  if (yes) {
    v = "yes";
  } else {
    v = "no";
  }
  return v.size();
}

// A local array from a literal holds its terminator.
// rules: STN-29
// expect: silver
char second_letter() {
  const char word[] = "ab";
  return word[1] == 'b' && word[2] == '\0' ? word[1] : '?';
}

// rules: STN-29
// expect: stone: not silver: array index out of bounds
// expect[esbmc]: stone: not silver: array bounds violated
char past_the_terminator(int i) {
  const char word[] = "ab";
  return word[i];
}

// A local array from a literal compared to a string.
// rules: STN-170, SLV-45
// expect: silver: assuming std::operator==, std::string size <= 4
bool is_on(const std::string& s) {
  const char on[] = "on";
  return s == on;
}

// A char array parameter read as a C string: the view ends at its '\0',
// wherever that is.
// rules: STN-170, SLV-45
// expect: silver: assuming
template <std::size_t N> std::size_t text_length(const char (&text)[N]) { return std::string_view(text).size(); }

// rules: STN-170, SLV-45
// expect: silver: assuming
std::size_t three() { return text_length("two"); }

// A '\0' inside the literal ends the C string there.
// rules: STN-170, SLV-45
// expect: silver: assuming
std::size_t cut_at_nul() { return text_length("a\0b"); }

// Its third character may lie past the '\0'.
// rules: STN-170, SLV-45
// expect: stone: not silver: precondition of
template <std::size_t N> char third_of(const char (&text)[N]) { return std::string_view(text)[2]; }

// rules: STN-170, SLV-45
// expect: stone: not silver
char third_of_two() { return third_of("ab"); }
