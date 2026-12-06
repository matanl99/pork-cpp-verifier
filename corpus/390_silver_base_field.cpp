// pork-args: --silver --vector-bound=4
//
// P-55 (SLV-46): en vektor som ärvs från en basklass. `d.bv` med bv i Base är
// d:s eget fält i den platta C-structen, också i en range-for. En lokal
// `const Base& b = d;` blir en kopia av basdelen, som ett const Base&-argument,
// men bara om inget kan ändra d medan b används (som SLV-42): Stone godtar
// `d.n = 3; return b.n;`, och där vore kopian ett annat program.

#include <vector>

struct Base {
  std::vector<int> bv;
  int n;
};
struct D : Base {
  int k;
};

// rules: SLV-46
// expect: silver: assuming
int derived_range(const D& d) {
  int s = 0;
  for (const int x : d.bv) s ^= x;
  return s;
}

// rules: SLV-46
// expect: silver: assuming
int derived_index(const D& d) {
  int s = 0;
  for (unsigned long i = 0; i < d.bv.size(); ++i) s ^= d.bv[i];
  return s;
}

// rules: SLV-46
// expect: silver: assuming
int via_base(const D& d) {
  const Base& b = d;
  int s = 0;
  for (const int x : b.bv) s ^= x;
  return s ^ b.n;
}

// Ändras efter sista användningen: kopian är samma program.
// rules: SLV-46
// expect: silver: assuming
int use_then_change(D d) {
  const Base& b = d;
  const int r = b.n;
  d.n = 3;
  return r ^ d.n;
}

// rules: SLV-46, SLV-42
// expect: stone: not silver: cannot translate to C: const reference 'b' to a base would be a copy in C, and an assignment may change what it refers to while it is used later
int field_then_use(D d) {
  const Base& b = d;
  d.n = 3;
  return b.n;
}

// rules: SLV-46, SLV-42
// expect: stone: not silver: cannot translate to C: const reference 'b' to a base would be a copy in C, and 'push_back' may change what it refers to while it is used later
int grow_then_use(D d) {
  const Base& b = d;
  d.bv.push_back(1);
  return b.n;
}
