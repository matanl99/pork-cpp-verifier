// One round of an unrolled loop against the rounds of the plain loop it
// replaces (DIA-4): reassociated sums and a polynomial hash with folded
// constants. CBMC's SAT back end gives no answer here within 10 s;
// Bitwuzla proves the equal pairs and refutes the wrong ones.

unsigned eight_plain(unsigned t, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e, unsigned f,
                     unsigned g, unsigned h) {
  t += a;
  t += b;
  t += c;
  t += d;
  t += e;
  t += f;
  t += g;
  t += h;
  return t;
}
PORK_EQUIVALENT(eight_plain)
unsigned eight_paired(unsigned t, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e, unsigned f,
                      unsigned g, unsigned h) {
  unsigned p = (a + e) + (b + f);
  unsigned q = (c + g) + (d + h);
  return t + (p + q);
}
PORK_EQUIVALENT(eight_plain)
unsigned eight_one_lost(unsigned t, unsigned a, unsigned b, unsigned c, unsigned d, unsigned e, unsigned f,
                        unsigned g, unsigned h) {
  unsigned p = (a + e) + (b + f);
  unsigned q = (c + g) + d;  // h is never added
  (void)h;
  return t + (p + q);
}

unsigned hash_plain(unsigned s, unsigned w, unsigned x, unsigned y, unsigned z) {
  s = s * 31u + w;
  s = s * 31u + x;
  s = s * 31u + y;
  s = s * 31u + z;
  return s;
}
PORK_EQUIVALENT(hash_plain)
unsigned hash_folded(unsigned s, unsigned w, unsigned x, unsigned y, unsigned z) {
  return s * 923521u + w * 29791u + x * 961u + y * 31u + z;
}
PORK_EQUIVALENT(hash_plain)
unsigned hash_one_off(unsigned s, unsigned w, unsigned x, unsigned y, unsigned z) {
  return s * 923521u + w * 29791u + x * 962u + y * 31u + z;  // 962 is not 31 * 31
}
