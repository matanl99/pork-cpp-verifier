// pork-args: --silver --no-warnings
// SLV-50: a plain local pointer without an initializer that Stone has shown
// is assigned before every read (STN-17) is translated as a C pointer.
#include <cassert>

struct Gauge {
  int level = 0;
};

// rules: SLV-50, STN-17
// expect: silver
int chosen_branch(bool high) {
  int low_mark = 1, high_mark = 9;
  int* mark;
  if (high) mark = &high_mark;
  else mark = &low_mark;
  assert(*mark == (high ? 9 : 1));
  return *mark;
}

// rules: SLV-50, STN-17
// expect: silver
int written_through(bool first) {
  int x = 1, y = 2;
  int* target;
  if (first) target = &x;
  else target = &y;
  *target = 7;
  assert(first ? x == 7 && y == 2 : y == 7 && x == 1);
  return x + y;
}

// rules: SLV-50, STN-17
// expect: silver
int member_through(bool which) {
  Gauge a, b;
  b.level = 5;
  const Gauge* g;
  if (which) g = &a;
  else g = &b;
  return g->level;
}

// rules: SLV-50, STN-17
// expect: silver: requires non-null 'fallback'
int guarded(bool own, int* fallback) {
  int mine = 4;
  int* p;
  if (own) p = &mine;
  else p = fallback;
  if (p != nullptr) return *p;
  return 0;
}

// rules: SLV-50, STN-17
// expect: stone: not silver (error): assertion
int wrong_claim(bool high) {
  int low_mark = 1, high_mark = 9;
  int* mark;
  if (high) mark = &high_mark;
  else mark = &low_mark;
  assert(*mark == 1);
  return *mark;
}

// rules: STN-17
// expect: not-stone: local variable 'p' may be read before it is assigned
int one_branch_only(bool take) {
  int a = 1;
  int* p;
  if (take) p = &a;
  return *p;
}
