// std-trust: builtin
#include <initializer_list>
#include <vector>
#include <iterator>
#include <ranges>

using Items = std::initializer_list<int>;

// rules: STN-89
// expect: stone: assuming
int choose(Items data) { return data.size() ? *data.begin() : 0; }

// rules: STN-89
// expect: stone: assuming
int skip_empty(Items data) {
  if (!data.size()) return -1;
  return *data.begin();
}

// rules: STN-112
// expect: stone: assuming
int via_std(const std::vector<int>& v) { return std::size(v) ? *v.data() : 0; }

// rules: STN-112
// expect: stone: assuming
int via_ranges(const std::vector<int>& v) { return std::ranges::size(v) ? *v.data() : 0; }

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int reversed(Items data) { return data.size() ? 0 : *data.begin(); }

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int shifted(Items data) { return data.size() + 1 ? *data.begin() : 0; }

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int ambiguous(bool pick, Items a, Items b) { return (pick ? a : b).size() ? *a.begin() : 0; }

// rules: STN-112
// expect: not-stone: loans: dereferences a pointer, which may be null
int stale(std::vector<int>& v) {
  if (!v.size()) return 0;
  v.clear();
  return *v.data();
}
