// Definitionerna. Lånemodellens sammanfattningar av dem gäller bara i den här
// TU:n; callers.cpp ser anrop utan sammanfattning (STN-62, STN-89).
#include "lib.hpp"

// rules: STN-62
// expect: stone: assuming
int sum(const std::vector<int>& v) {
  int s = 0;
  for (int x : v) s += x;
  return s;
}

// rules: STN-62
// expect: stone: assuming
const int& at0(const std::vector<int>& v) { return v[0]; }

// rules: STN-62
// expect: stone: assuming
void touch(std::vector<int>& v) {
  if (!v.empty()) v[0] = 1;
}

// rules: STN-62
// expect: stone: assuming
void grow(std::vector<int>& v) { v.push_back(1); }

// rules: STN-89
// expect: stone: assuming
void Box::drop() { p.reset(); }

// rules: STN-89
// expect: stone: assuming
void Box::fill() { p = std::make_unique<R>(R{1}); }

// rules: STN-89
// expect: stone: assuming
int Box::get() const { return p->v; }

// I samma TU används sammanfattningarna: touch skriver bara element, fill fyller.
// rules: STN-62
// expect: stone: assuming
int touch_here(std::vector<int>& v) {
  int& r = v[0];
  touch(v);
  return r;
}

// rules: STN-89
// expect: stone: assuming
int fill_here(Box& b) {
  b.drop();
  b.fill();
  return b.get();
}
