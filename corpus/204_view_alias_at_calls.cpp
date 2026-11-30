// Aliasregeln (G3, STN-62) för vyer som skickas med referens: en skrivning
// genom en vy i en parameter (`x.s[0] = 1` med `std::span<int> s`) är en
// skrivning genom det parametern håller (STN-126). Två operander som kan
// hålla samma lagring avvisas, också en kopia som delar den och två
// parametrar som anroparen inte vet något om.
// Hittat i en granskning (testsamlingen, false_stone_trusted_view_alias).
#include <span>
#include <vector>

struct SpanBox {
  std::span<int> s;
};

// rules: STN-62, STN-126
// expect: stone: assuming type std::span
int two(SpanBox& x, SpanBox& y) {
  x.s[0] = 1;
  y.s[0] = 2;
  return x.s[0];
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'v[*]' and 'v[*]' of the call to 'two' may be the same object
int same_storage(std::vector<int>& v) {
  SpanBox x{v};
  SpanBox y{v};
  return two(x, y);
}

// rules: STN-62, STN-126
// expect: not-stone: loans:
int same_object(std::vector<int>& v) {
  SpanBox x{v};
  return two(x, x);
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'v[*]' and 'v[*]' of the call to 'two' may be the same object
int copy_shares(std::vector<int>& v) {
  SpanBox x{v};
  SpanBox c = x;
  return two(x, c);
}

// Två parametrar kan hålla samma lagring: anroparen vet inte.
// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'x' and 'what 'y' holds[*]' of the call to 'two' may be the same object
int two_params(SpanBox& x, SpanBox& y) {
  return two(x, y);
}

struct HS {
  SpanBox b;
};

// rules: STN-62, STN-126
// expect: stone: assuming type std::span
int hs2(HS& x, HS& y) {
  x.b.s[0] = 1;
  y.b.s[0] = 2;
  return x.b.s[0];
}

// rules: STN-62, STN-126
// expect: not-stone: loans: operands 'v[*]' and 'v[*]' of the call to 'hs2' may be the same object
int hs_same(std::vector<int>& v) {
  HS x{SpanBox{v}};
  HS y{SpanBox{v}};
  return hs2(x, y);
}

// --- Godkänns ---

// rules: STN-62, STN-126
// expect: stone: assuming
int distinct(std::vector<int>& v, std::vector<int>& w) {
  SpanBox x{v};
  SpanBox y{w};
  return two(x, y);
}

// rules: STN-62, STN-126
// expect: stone: assuming
int hs_distinct(std::vector<int>& v, std::vector<int>& w) {
  HS x{SpanBox{v}};
  HS y{SpanBox{w}};
  return hs2(x, y);
}
