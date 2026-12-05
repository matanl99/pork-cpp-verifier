// P-40 (STN-21): ett anrop med sidoeffekt inne i ett större uttryck får samma
// flöde som den omskrivna formen med en egen sats.
// flow: return <- n
// flow: n <- n (always written)
int bump(int& n) {
  n = n + 1;
  return n;
}

struct IScale {
  virtual int scale(int x) = 0;
  virtual ~IScale() = default;
};

// flow: return <- start
int times_inline(int start) {
  int n = start;
  return bump(n) * 2;
}

// flow: return <- start
int times_split(int start) {
  int n = start;
  const int r = bump(n);
  return r * 2;
}

// flow: return <- start, y
int plus_value(int start, int y) {
  int n = start;
  return bump(n) + y;
}

// flow: return <- s, x
// flow: s <- s, x (maybe written)
int port_inline(IScale& s, int x) { return s.scale(x) + 1; }

// flow: return <- s, x
// flow: s <- s, x (maybe written)
int port_split(IScale& s, int x) {
  const int r = s.scale(x);
  return r + 1;
}
