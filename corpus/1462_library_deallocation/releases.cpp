// pork-args: --allocation
// STN-270: the release of storage by the library's global operator delete
// is no allocation, also when the compiler declares it itself (no header)
// and the trust file names it. Only the new-expression allocates.

// rules: STN-270
// expect: stone: assuming operator delete; requires exclusive ownership of the first argument
// expect-allocates: nothing
void give_back(int* cell) noexcept { delete cell; }

// rules: STN-270
// expect: stone: assuming operator delete, operator new
// expect-allocates: new int at
int borrowed_once(int x) {
  int* cell = new int(x);
  int seen = *cell;
  delete cell;
  return seen;
}
