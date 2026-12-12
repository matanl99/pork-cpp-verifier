// --reasons-out (docs/reasons.md): every reason per function, not only the
// first. tests/check_reasons.py reads the `// reasons:` and `// callees:` lines
// above a function (before its `// expect:` line): each named rule and kind
// must be among its reasons in that order, and each named function among its callees.
// Stone still stops at the first reason; the verdicts here are today's.

int counter = 0;

struct Cache {
  mutable int hits = 0;
  int value = 0;

  // Three obstacles of their own: the mutable field of the class (STN-7),
  // pointer arithmetic (STN-39) and a global (STN-22).
  // rules: STN-7, STN-39, STN-22
  // reasons: STN-7 field-type, STN-39 pointer-arithmetic, STN-22 global
  // expect: not-stone: member of non-object type Cache (field 'hits' of Cache is mutable)
  int get(const int* p, int n) const {
    const int* q = p + n;
    counter = counter + 1;
    return *q + value;
  }
};

int next();

// One obstacle of its own; the call is not a reason here but a callee.
// rules: STN-22
// reasons: STN-22 global
// callees: next
// expect: not-stone: uses variable 'counter' with static storage
int bump() {
  counter = counter + 1;
  return next();
}

// rules: STN-22
// expect: not-stone: uses variable 'counter' with static storage
int next() { return counter; }

// Only a callee: today's reason is the call, the file names the callee.
// rules: STN-23
// reasons:
// callees: bump
// expect: not-stone: calls non-stone 'bump'
int via() { return bump(); }

// rules: STN-1
// expect: stone
int fine(int a) { return a + 1; }
