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
struct Cell {
  int value;
  Cell() : value(0) {}
  ~Cell() noexcept {}
};
int indexed(unsigned n) {
  Cell* p = new Cell[n];
  delete[] p;
  return 0;
}
int via_indexed(unsigned n) { return indexed(n); }
