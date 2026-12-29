// pork-args: --no-warnings
// std-trust: builtin
#include <array>
#include <iostream>
#include <pork/annotations.hpp>

// rules: BRZ-2
// expect: bronze
char first(char x) {
  PORK_DEPENDS_RESULT(x);
  char a[]{0, 0};
  *a = x;
  return a[0];
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on x
// expect-violation
char omitted(char x) {
  PORK_DEPENDS_RESULT();
  char a[]{0, 0};
  *(a) = x;
  return a[0];
}

// rules: BRZ-2
// expect: bronze
int separate(int x, int y, int& out) {
  PORK_DEPENDS(out, x);
  PORK_DEPENDS_RESULT(y);
  int a[]{0, 0};
  a[1] = y;
  *a = x;
  out = a[0];
  return a[1];
}

// rules: BRZ-2, BRZ-7
// expect: stone: not bronze: the assignment to 'a[0]'
// expect-violation
int overwrite(int x, int y) {
  PORK_DEPENDS_RESULT(y);
  int a[]{0, 0};
  a[0] = x;
  *a = y;
  return *a;
}

// rules: BRZ-2
// expect: stone: not bronze: the result depends on x
// expect-violation
int read_first(int x) {
  PORK_DEPENDS_RESULT();
  int a[]{0, 0};
  a[0] = x;
  return *a;
}

// rules: BRZ-2, STN-170
// expect: bronze: assuming
char separator(char c) {
  PORK_DEPENDS_RESULT(c);
  char sep[]{0, 0};
  *sep = c;
  std::cout << sep;
  return sep[0];
}

// rules: STN-89
// expect: not-stone
void empty(char x) {
  std::array<char, 0> a{};
  *a.begin() = x;
}

// rules: BRZ-2
// expect: stone: not bronze: flow not computed: assignment to something that is not a known place
// expect-violation
char alias(char x, bool second) {
  PORK_DEPENDS_RESULT(x, second);
  char a[]{0, 0};
  char* ptr = second ? &a[1] : &a[0];
  *ptr = x;
  return a[0];
}
