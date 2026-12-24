// rules: STN-248
// expect: not-stone: reserved compiler or runtime function name
extern "C" int memset(int x) { return x; }

// rules: STN-248
// expect: stone
int dirty(int n) {
  int a[400];
  for (int i = 0; i < 400; ++i) a[i] = 7;
  return a[n < 0 || n > 399 ? 0 : n];
}

// rules: STN-248
// expect: stone
int pick(int i) {
  if (i < 0 || i > 3) return 0;
  int idx[400] = {};
  const int t[4] = {1, 2, 3, 4};
  return t[idx[i * 100]];
}
// rules: STN-248
// expect: not-stone: reserved compiler or runtime function name
extern "C" int memcpy(int x) { return x; }
// rules: STN-248
// expect: not-stone: reserved compiler or runtime function name
extern "C" void __stack_chk_fail() {}
// rules: STN-248
// expect: not-stone: reserved compiler or runtime function name
int _Reserved() { return 0; }
// rules: STN-248
// expect: not-stone: reserved compiler or runtime function name
extern "C" int strlen(int n) { return n; }
namespace local {
// rules: STN-248
// expect: stone
int memcpy(int n) { return n; }
}
