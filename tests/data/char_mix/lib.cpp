// A library built with -fsigned-char: its receipt's contract names plain char.
#include <pork/annotations.hpp>
int negative_one() {
  PORK_POST(int r, r == (static_cast<char>(-1) < 0 ? 1 : 0));
  char c = -1;
  return c < 0 ? 1 : 0;
}
