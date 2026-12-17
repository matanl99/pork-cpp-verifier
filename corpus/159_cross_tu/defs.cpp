// The definitions. The loan model's summaries of them also hold in the
// units that call them (STN-62, STN-89): callers.cpp and mid.cpp.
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

// In the same unit: touch writes only elements, fill fills.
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

// The result borrows only a.
// rules: STN-62
// expect: stone: assuming
const int& first_of(const std::vector<int>& a, const std::vector<int>& b) {
  (void)b.size();
  return a[0];
}

// rules: STN-62
// expect: stone
void add_to(int& x, const int& y) { x += y; }

// Rejected here: no summary for other units.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'r' borrows 'v[*]' and is used later
void touch_unchecked(std::vector<int>& v) {
  int& r = v[0];
  v.push_back(1);
  r = 2;
}

// An explicit instantiation definition: the body of the instance is here only.
// rules: STN-62
// expect: stone: assuming
template <class T> void touch_each(std::vector<T>& v) {
  if (!v.empty()) v[0] = T{};
}

// rules: STN-62
// expect: stone: assuming
template <class T> void grow_each(std::vector<T>& v) {
  v.push_back(T{});
}

template void touch_each<int>(std::vector<int>& v);
template void grow_each<int>(std::vector<int>& v);
