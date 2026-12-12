// SLV-109: the right side of an assignment runs before the left. When it
// shrinks the vector the left side indexes, the index check comes after.
// pork-args: --silver
// std-trust: builtin
#include <vector>

// rules: SLV-1
// expect: silver: assuming
inline int drain(std::vector<int>& xs) {
  xs.clear();
  return 4;
}

// rules: SLV-1
// expect: silver: assuming
inline int grow(std::vector<int>& xs) {
  xs.push_back(2);
  return 6;
}

// rules: SLV-109
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
void store_after_drain(std::vector<int>& xs) {
  if (xs.size() < 2) return;
  xs[0] = drain(xs);
}

// rules: SLV-109
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size()
void add_after_drain(std::vector<int>& xs) {
  if (xs.size() < 2) return;
  xs[1] += drain(xs);
}

// The right side grows the vector first, so the index is within it.
// rules: SLV-109
// expect: silver: assuming
void store_after_growth(std::vector<int>& xs) {
  xs.clear();
  xs[0] = grow(xs);
}
