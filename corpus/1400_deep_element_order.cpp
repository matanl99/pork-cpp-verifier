// STN-177: the elements' own operator< is checked however deeply the
// class is nested in std::pair, std::tuple, std::optional and std::variant,
// in a range or as a set key.
// std-trust: builtin
#include <algorithm>
#include <optional>
#include <set>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

struct Loose {
  int v;
  // rules: STN-1
  // expect: stone
  bool operator<(const Loose& o) const { return v <= o.v; }
};

struct Tight {
  int v;
  // rules: STN-1
  // expect: stone
  bool operator<(const Tight& o) const { return v < o.v; }
};

using Deep = std::pair<int, std::optional<std::tuple<std::optional<Loose>>>>;

// Five levels from the vector to the class.
// rules: STN-177
// expect: not-stone: calls std::sort, which compares by 'Loose::operator<' (a <= b), which is not a strict weak ordering
void sort_deep(std::vector<Deep>& v) { std::sort(v.begin(), v.end()); }

// Deeper still, through a variant.
// rules: STN-177
// expect: not-stone: calls std::sort, which compares by 'Loose::operator<' (a <= b)
void sort_deeper(std::vector<std::variant<int, std::pair<int, Deep>>>& v) { std::sort(v.begin(), v.end()); }

// As a set key.
// rules: STN-177
// expect: not-stone: orders by 'Loose::operator<' (a <= b), which is not a strict weak ordering
int set_of_deep(const Deep& d) {
  std::set<Deep> s;
  s.insert(d);
  return static_cast<int>(s.size());
}

// A strict one as deeply nested is assumed, by name.
// rules: STN-177
// expect: stone: assuming strict weak order 'Tight::operator<'
void sort_deep_tight(std::vector<std::pair<int, std::optional<std::tuple<std::optional<Tight>>>>>& v) {
  std::sort(v.begin(), v.end());
}
