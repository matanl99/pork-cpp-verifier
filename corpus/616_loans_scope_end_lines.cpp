// STN-62: a loan of a place that goes out of scope names the line where the
// place stops existing and the line of the next read of the borrower, for a
// block, an if, a loop and a destructor that reads the loan.
// std-trust: builtin
#include <span>
#include <vector>

// rules: STN-62
// expect: not-stone: loans: 'q' borrows 'cell', which goes out of scope at line 16 while 'q' is used at line 18
int block_then_read(bool wide) {
  const int* q = nullptr;
  {
    int cell = wide ? 40 : 4;
    q = &cell;
    ++cell;
  }
  int bias = 2;
  return *q + bias;
}

// rules: STN-62
// expect: not-stone: loans: 'q' borrows 'cell', which goes out of scope at line 25 while 'q' is used at line 26
int if_then_read(bool set) {
  const int* q = nullptr;
  if (set) { int cell = 7; q = &cell; }
  return q == nullptr ? 0 : *q;
}

// rules: STN-62
// expect: not-stone: loans: 'q' borrows 'cell', which goes out of scope at line 36 while 'q' is used at line 37
int loop_then_read(int rounds) {
  const int* q = nullptr;
  for (int k = 0; k < rounds; ++k) {
    int cell = k * 3;
    q = &cell;
  }
  return q == nullptr ? -1 : *q;
}

// The assignment `q = ...` before the read is not the use.
// rules: STN-62
// expect: not-stone: loans: 'q' borrows 'cell', which goes out of scope at line 48 while 'q' is used at line 50
int write_then_read(bool keep) {
  const int* q = nullptr;
  {
    int cell = 5;
    q = &cell;
  }
  if (!keep) q = nullptr;
  return q == nullptr ? 0 : *q;
}

struct Peek {
  std::span<const int> seen;
  // rules: STN-124
  // expect: stone: assuming
  ~Peek() { (void)seen.size(); }
};

// rules: STN-62, STN-124
// expect: not-stone: loans: 'peek' borrows 'store[*]', which goes out of scope at line 67 while 'peek''s destructor may use it later
int destructor_reads() {
  Peek peek;
  {
    std::vector<int> store{1, 2};
    peek.seen = store;
  }
  return 0;
}
