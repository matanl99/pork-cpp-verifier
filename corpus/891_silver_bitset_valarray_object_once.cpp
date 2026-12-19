// pork-args: --silver
// std-trust: builtin
//
// The models of std::bitset and std::valarray write the object's
// expression in a loop or not at all (size()). A temporary object is
// evaluated once into a variable; the result of a modifying call or an
// assignment (a.set(), a += 1), which the model would have to change in
// place, is not translated yet.

#include <bitset>
#include <valarray>

// rules: SLV-184
// expect: silver: assuming
bool temporary_counted_once(unsigned long x) { return std::bitset<8>(x).count() <= 8; }

// rules: SLV-184, SLV-6
// expect: stone: not silver: division by zero
unsigned long temporary_size_evaluated(unsigned long x) { return std::bitset<8>(10ul / x).size(); }

// rules: SLV-184
// expect: stone: not silver: cannot translate to C: std::bitset::size on the result of a call or an assignment (not translated yet)
unsigned long after_set() {
  std::bitset<8> a;
  return a.set().size();
}

// rules: SLV-184
// expect: stone: not silver: cannot translate to C: std::bitset::count on the result of a call or an assignment (not translated yet)
unsigned long after_flip() {
  std::bitset<8> a;
  return a.flip().count();
}

// rules: SLV-185
// expect: stone: not silver: cannot translate to C: std::valarray::sum on the result of a call or an assignment (not translated yet)
int after_add() {
  std::valarray<int> a{0, 0};
  return (a += 1).sum();
}
