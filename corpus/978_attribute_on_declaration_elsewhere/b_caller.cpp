[[gnu::flatten]] int flat(int x);
__attribute__((noipa)) int kept(int x);
[[nodiscard]] int plain(int x);
// rules: STN-251
// expect: not-stone: calls non-stone 'flat'
int use_flat(int x) { return flat(x); }
// rules: STN-251
// expect: not-stone: calls non-stone 'kept'
int use_kept(int x) { return kept(x); }
// rules: STN-251
// expect: stone
int use_plain(int x) { return plain(x); }
