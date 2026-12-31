// pork-args: --silver
//
// SLV-242, STN-244: a local array owner of arithmetic elements. Stone
// proves the release and that elements are written only through the
// original owner while nothing borrows them; Silver checks the length and
// every index against bounded storage.

// rules: SLV-242, STN-244
// expect: silver: assuming operator delete[], operator new[]
int squares() {
  int* table = new int[5]{};
  for (int k = 0; k < 5; ++k) table[k] = k;
  for (int k = 0; k < 5; ++k) table[k] *= table[k];
  int last = table[4];
  delete[] table;
  return last;
}

// rules: SLV-242, STN-244
// expect: silver: assuming local array size <= 16, operator delete[], operator new[]
unsigned count_flags(unsigned slots, unsigned char mark) {
  unsigned char* flags = new unsigned char[slots]{};
  for (unsigned k = 0; k < slots; ++k) flags[k] = mark;
  unsigned set = 0;
  for (unsigned k = 0; k < slots; ++k) {
    unsigned char f = flags[k];
    if (f) set += 1u;
  }
  delete[] flags;
  return set;
}

// rules: SLV-242, STN-244
// expect: stone: not silver (error): array index out of bounds
long past_end(unsigned slots) {
  long* values = new long[slots]{};
  long total = 0;
  // analyzer: core.uninitialized.Assign: the read past the end is an index error, which Silver reports (array index out of bounds)
  for (unsigned k = 0; k <= slots; ++k) total += values[k];
  delete[] values;
  return total;
}

// rules: SLV-242, STN-244
// expect: stone: not silver (error): array new length out of range
void signed_length(int slots) {
  short* values = new short[slots]{};
  delete[] values;
}

// rules: STN-244
// expect: not-stone: local ownership: live owner at end of function
void forgotten(unsigned slots) {
  int* values = new int[slots]{};
  values[0] = 1;
}

// rules: STN-244
// expect: not-stone: local ownership: second delete
void released_twice(unsigned slots) {
  int* values = new int[slots]{};
  delete[] values;
  delete[] values;
}

// rules: STN-244
// expect: not-stone: local ownership: released at line
int read_after(unsigned slots) {
  int* values = new int[slots]{};
  delete[] values;
  return values[0];
}

// rules: STN-244
// expect: not-stone: local ownership: unsupported statement
void through_alias(unsigned slots) {
  int* values = new int[slots]{};
  int* alias = values;
  alias[0] = 2;
  delete[] values;
}

// rules: STN-244
// expect: not-stone: local ownership: element written at line
int stale_view(int x) {
  int* values = new int[3]{};
  const int& first = values[0];
  values[0] = x;
  int seen = first;
  delete[] values;
  return seen;
}
