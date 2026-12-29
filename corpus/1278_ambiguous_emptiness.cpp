// std-trust: builtin
#include <initializer_list>
#include <vector>

using Items = std::initializer_list<int>;

// The selected list may be b even when a is empty.
// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int wrong_list(bool pick, Items a, Items b) {
  if ((pick ? a : b).size() > 0) return *a.begin();
  return 0;
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int wrong_branch(bool pick, Items a, Items b) {
  if ((pick ? a : b).size() == 0) return 0;
  return *b.begin();
}

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int wrong_vector(bool pick, const std::vector<int>& a, const std::vector<int>& b) {
  return (pick ? a : b).empty() ? 0 : *a.data();
}

// rules: STN-89
// expect: stone: assuming
int one_list(Items a) { return a.size() > 0 ? *a.begin() : 0; }

// rules: STN-112
// expect: stone: assuming
int one_vector(const std::vector<int>& a) { return a.empty() ? 0 : *a.data(); }

// rules: STN-89
// expect: stone: assuming
int known_list(bool pick, Items a, Items b) {
  if (a.size() > 0) {
    if ((pick ? a : b).size() > 0) return *a.begin();
  }
  return 0;
}

// rules: STN-112
// expect: stone: assuming
int known_vector(bool pick, const std::vector<int>& a, const std::vector<int>& b) {
  if (!a.empty()) {
    if (!(pick ? a : b).empty()) return *a.data();
  }
  return 0;
}
