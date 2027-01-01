// SLV-259, SLV-260: heap queries count new and std::make_unique. The search
// starts at 0 and takes the peak of each counterexample as the next bound,
// so with CBMC each of these gets its least bound. ESBMC's trace gives no
// peak, so its search doubles b and may stop at a larger bound
// (expect-heap[esbmc]). A release is not counted yet
// unless it is the delete of a local owner, which leaves a bound larger
// than the least, never smaller.
// pork-args: --silver --heap
// std-trust: builtin
#include <memory>
#include <pork/annotations.hpp>

struct Pair {
  int first;
  long second;
};

// One object of 16 bytes.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 16 bytes (requested)
// expect: silver: assuming libstdc++ allocation sizes
int one(int k) {
  auto p = std::make_unique<Pair>();
  p->first = k;
  return p->first;
}

// Two owners live at once: 16 + 4.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 20 bytes (requested)
// expect-heap[esbmc]: heap <= 32 bytes (requested)
// expect: silver: assuming libstdc++ allocation sizes
int both(int k) {
  auto p = std::make_unique<Pair>();
  auto q = std::make_unique<int>(k);
  return p->first + *q;
}

// Up to three requests of 8 bytes, through the recursion.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 24 bytes (requested)
// expect-heap[esbmc]: heap <= 32 bytes (requested)
// expect: silver: assuming libstdc++ allocation sizes
int depth(int k) {
  PORK_PRE(k >= 0 && k <= 3);
  if (k == 0) return 0;
  auto p = std::make_unique<long>(k);
  return static_cast<int>(*p % 8) + depth(k - 1);
}

// n elements of 4 bytes, n at most 3 by the precondition. The model
// bounds a std::unique_ptr<T[]>, so the bound says so.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 12 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 16 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int elements(int n) {
  PORK_PRE(n >= 1 && n <= 3);
  // The owner is only made and destroyed.
  // expect-warning: the initialisation of 'p' has no effect
  std::unique_ptr<int[]> p = std::make_unique<int[]>(static_cast<std::size_t>(n));
  return n;
}

// Reading an element allocates nothing (STN-271), so the bound is that of
// the elements.
// rules: SLV-259, SLV-260
// expect-heap: heap <= 12 bytes (requested, up to 16 elements)
// expect-heap[esbmc]: heap <= 16 bytes (requested, up to 16 elements)
// expect: silver: assuming libstdc++ allocation sizes
int indexed(int n) {
  PORK_PRE(n >= 1 && n <= 3);
  auto p = std::make_unique<int[]>(static_cast<std::size_t>(n));
  p[0] = n;
  return p[0];
}

// An operation STN-270 says may allocate, which the model does not count.
// rules: SLV-259
// expect-heap: heap unknown (std::shared_ptr::~shared_ptr (destroys a type it does not name) at
// expect: silver: assuming
int shared_once(int n) {
  PORK_PRE(n >= 1 && n <= 3);
  std::shared_ptr<int> p = std::make_shared<int>(n);
  return *p;
}
