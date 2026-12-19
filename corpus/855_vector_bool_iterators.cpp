// std-trust: builtin
//
// The iterators of std::vector<bool> are loan values; `*it` is the bit,
// read as bool or assigned a bool, as v[i] is.

#include <algorithm>
#include <vector>

// rules: STN-242
// expect: stone: assuming
long count_set(const std::vector<bool>& v) { return std::count(v.begin(), v.end(), true); }

// rules: STN-38, STN-242
// expect: stone: assuming
void flip_all(std::vector<bool>& v) {
  for (auto it = v.begin(); it != v.end(); ++it) *it = !*it;
}

// rules: STN-242
// expect: stone: assuming
bool append(std::vector<bool>& v) {
  v.emplace_back(true);
  return v.back();
}

// rules: STN-242
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]'
bool iterator_kept_over_push_back() {
  std::vector<bool> v{true};
  auto it = v.begin();
  v.push_back(false);
  return *it;
}

// rules: STN-242
// expect: not-stone: loans: compares 'a[*]' with 'b[*]', which are not known to be the same object
bool iterators_of_two_vectors() {
  std::vector<bool> a{true};
  std::vector<bool> b{true};
  return a.begin() == b.begin();
}

// rules: STN-38, STN-242
// expect: not-stone: local variable 'r' has type reference
bool proxy_kept(std::vector<bool>& v) {
  auto r = *v.begin();
  return r;
}
