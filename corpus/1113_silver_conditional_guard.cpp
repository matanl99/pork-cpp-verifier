// pork-args: --silver
//
// SLV-31: a `?:` whose branch computes is checked under its condition with
// both provers. The C has an `if` into a temporary for it.

struct V {
  int n;
};

// rules: SLV-31
// expect: silver
int nested(const V* p) { return p != nullptr ? (p->n != 0 ? 100 / p->n : 0) : 0; }

// rules: SLV-31
// expect: silver
int either(const V* p) { return p == nullptr || p->n == 0 ? 0 : 100 / p->n; }

// rules: SLV-31
// expect: silver
int divisor(const V* p, int k) { return k != 0 && p != nullptr ? p->n / (k > 0 ? k : 1) : 0; }

// rules: SLV-31
// expect: silver
int in_sum(const V* p) { return 1 + (p != nullptr && p->n != 0 ? 100 / p->n : 0); }

// rules: SLV-31
// expect: silver
int assigned(const V* p) {
  int r = p != nullptr && p->n > 0 && p->n < 1000 ? p->n + 1 : 0;
  return r;
}

// The branch's own fault is still found.
// rules: SLV-31
// expect: stone: not silver (error): division by zero in 100 / p->n
// expect[esbmc]: stone: not silver (error): division by zero
int unchecked(const V* p) { return p != nullptr ? 100 / p->n : 0; }
