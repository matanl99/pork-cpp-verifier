// STN-191: a position in a local array given to a std function writes
// only the array's elements (a weak write: the others keep their values),
// with values from all arguments.
#include <algorithm>
#include <string>

// flow: return <- c, x
int filled(int x, int c) {
  int a[4]{x, x, x, x};
  std::fill(a, a + 4, c);
  return a[0];
}

// flow: return <- x, y
int sorted(int x, int y) {
  int a[2]{x, y};
  std::sort(a, a + 2);
  return a[0];
}

// flow: return <- c, p
char copied(const std::string& p, char c) {
  char b[4]{c, c, c, c};
  p.copy(b, 2);
  return b[3];
}
