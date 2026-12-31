#include <pork/annotations.hpp>

int owned(int x) {
  int* p = new int(x);
  int result = *p;
  delete p;
  return result;
}

int direct(int x) { return owned(x); }
int indirect(int x) { return direct(x); }

int independent(int x) {
  PORK_POST(int result, result == x);
  return x;
}
int indexed(unsigned i) {
  int* p = new int[4]{};
  int x = p[i];
  delete[] p;
  return x;
}
int via_indexed(unsigned i) { return indexed(i); }
