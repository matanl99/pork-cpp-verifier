// STN-170: text that is a C string by its form. A char array from a
// literal keeps its terminator when it is const, or when the function only
// writes it at constant indices before the terminator; a template `const T&`
// with T = char[N] needs a C string of its caller, as a `const char*`
// parameter does.
// std-trust: builtin
#include <algorithm>
#include <iostream>

const char kBanner[] = "== report ==";

// rules: STN-170
// expect: stone: assuming output std::cout
void banner() { std::cout << kBanner << '\n'; }

// rules: STN-170
// expect: stone: assuming output std::cout
void initial_capital() {
  char word[] = "harbour";
  word[0] = 'H';
  std::cout << word << '\n';
}

template <class Text>
// rules: STN-170
// expect: caption<char[6]>: stone: requires C string 'label'
// expect: caption<char[11]>: stone: requires C string 'label'
// expect: caption<char[3]>: stone: requires C string 'label'
void caption(const Text& label) {
  std::cout << "[" << label << "]\n";
}

// rules: STN-170
// expect: stone: assuming output std::cout
void captions() {
  caption("north");
  caption("south-east");
}

// std::max of literals orders their addresses, not their text: unspecified
// for unrelated objects (STN-39), so no C string Stone knows.
// rules: STN-170, STN-39
// expect: not-stone
void last_name() { std::cout << std::max({"ash", "birch", "alder"}) << '\n'; }

// rules: STN-170
// expect: not-stone: argument 1 of the call to 'caption<char[3]>' must be a C string
void unterminated_caption() {
  const char code[3] = {'N', 'E', 'W'};
  caption(code);
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void overwritten_end() {
  char word[] = "ok";
  word[2] = '!';
  std::cout << word << '\n';
}

// rules: STN-170
// expect: not-stone: inserts a value of type const char *
void written_anywhere(int at) {
  char word[] = "tide";
  word[at % 4] = 'x';
  std::cout << word << '\n';
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"banner", [] { banner(); return 0; }},
               {"initial_capital", [] { initial_capital(); return 0; }},
               {"captions", [] { captions(); return 0; }})
#endif
