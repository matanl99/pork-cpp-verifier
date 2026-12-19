// Built with -fsigned-char in the mixed run: c is -1 here.
int down(int);
int reference(int x) {
  char c = -1;
  return c < 0 ? 1 : 0;
}
// a call into the other unit, the other way
int upward(int x) { return down(x) + 1; }
