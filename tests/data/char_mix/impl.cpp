// Built with -funsigned-char in the mixed run.
#include <pork/annotations.hpp>
int reference(int);
int actual(int x) {
  PORK_POST(int r, r == 0);
  return reference(x);
}
int divide(int x) { return 12 / (1 - reference(x)); }
int down(int x) {
  char c = -1;
  return c < 0 ? 0 : 1;
}
