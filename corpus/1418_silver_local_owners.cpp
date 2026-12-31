// pork-args: --silver --local-owners
//
// SLV-242, STN-244: Silver proves the functions Stone accepts with a local
// owner. The allocation is an object on the heap and the owner and its
// loans are pointers to it, so a read sees what a lent call wrote. A
// factory returns the pointer; a consumer is proved for an object on the
// heap. Stone proves the release; Silver looks for run-time errors.

struct Cell {
  int value;
  // rules: SLV-242
  // expect: silver
  explicit Cell(int v) : value(v) {}
  // rules: SLV-242
  // expect: silver
  ~Cell() noexcept {}
};

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete, operator new
int scalar_copy(int x) {
  int* p = new int(x);
  const int* q = p;
  int r = *q;
  delete p;
  return r;
}

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete, operator new
int value_object(int x) {
  Cell* p = new Cell(x);
  const int& r = p->value;
  int v = r;
  delete p;
  return v;
}

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete, operator new
int counted_loop() {
  int s = 0;
  for (int i = 1; i <= 3; ++i) {
    int* p = new int(i);
    delete p;
  }
  return s;
}

// The cleanup before the rethrow is translated; the throw itself leaves
// the function, an error in Silver (SLV-43).
// rules: SLV-242, STN-244
// expect: stone: not silver (error): throw an exception is reachable at 1418_silver_local_owners.cpp:57; assuming operator delete, operator new
void cleanup_path(bool fail) {
  int* p = new int(7);
  try {
    if (fail) throw 1;
  } catch (...) {
    delete p;
    throw;
  }
  delete p;
}

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete, operator new
int* make(int x) { return new int(x); }

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete; requires exclusive ownership of the first argument
void release(int* p) noexcept { delete p; }

// rules: SLV-242, STN-244
// expect: silver: requires non-null 'p'
void set_five(int* p) noexcept { *p = 5; }

// rules: SLV-242
// expect: silver: requires non-null 'p'
int shifted(const int* p) noexcept { return *p > 5 ? *p - 5 : 1; }

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete, operator new
int returned_owner(int x) {
  int* p = make(x);
  int r = shifted(p);
  release(p);
  return r;
}

// rules: SLV-242
// expect: stone: not silver (error): division by zero in 10 / (*p % 5) at 1418_silver_local_owners.cpp:93; requires non-null 'p'
// expect[esbmc]: stone: not silver (error): division by zero at 1418_silver_local_owners.cpp:93; requires non-null 'p'
int divide(const int* p) noexcept { return 10 / (*p % 5); }

// The read after the lent call sees its write: 10 / (5 % 5).
// rules: SLV-242, STN-244
// expect: stone: not silver (error): division by zero in 10 / (*p % 5) at 1418_silver_local_owners.cpp:93; assuming operator delete, operator new
// expect[esbmc]: stone: not silver (error): division by zero at 1418_silver_local_owners.cpp:93; assuming operator delete, operator new
int lent_then_read(int x) {
  int* p = new int(x);
  set_five(p);
  int r = divide(p);
  delete p;
  return r;
}
