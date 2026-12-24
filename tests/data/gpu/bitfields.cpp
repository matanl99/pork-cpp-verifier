struct Flags {
  unsigned ready : 1;
  unsigned mode : 3;
  unsigned count : 4;
  int delta : 5;
};
int mode_div(Flags f) { return 10 / (int(f.mode) - 5); }
int wraps(Flags f) {
  f.count = f.count + 1u;
  return 8 / int(f.count);
}
int both(Flags f) {
  if (f.ready && f.mode == 2u) return 6 / (int(f.count) - 9);
  return 0;
}
int negative(Flags f) { return 7 / (f.delta + 16); }
int store(unsigned x) {
  Flags f{};
  f.mode = x;
  return 3 / (int(f.mode) - 7 + int(x == 15u));
}
int safe_bits(Flags f) { return int(f.mode) + int(f.count) + f.delta; }
