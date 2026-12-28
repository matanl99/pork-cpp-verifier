// std-trust: builtin
// pork-args: --silver
#include <algorithm>
#include <array>
#include <cassert>
#include <span>
#include <vector>

// rules: SLV-48
// expect: silver
bool odd(const int& n) { return n % 2 != 0; }

struct Above {
  int limit;
  // rules: SLV-48
  // expect: silver
  bool operator()(int n) const { return n > limit; }
};

struct Leaf { int k; int v; };

// rules: SLV-48
// expect: silver: assuming
void predicates() {
  const std::vector<int> v{2, 1, 4};
  auto pos = std::find_if(v.begin(), v.end(), odd);
  assert(pos == v.begin() + 1);
  assert(std::count_if(v.begin(), v.end(), Above{1}) == 2);
}

// rules: SLV-48
// expect: silver: assuming
void projected() {
  const std::array<Leaf, 3> data{{{1, 2}, {2, 0}, {1, 7}}};
  auto r = std::ranges::count(data, 1, &Leaf::k);
  auto s = std::ranges::count_if(data, odd, [](const Leaf& l) { return l.v; });
  assert(r == 2 && s == 1);
}

// rules: SLV-48
// expect: silver: assuming
void positions() {
  const std::vector<int> v{2, 4, 3, 5};
  auto p = std::ranges::find_if(v.begin() + 1, v.end(), odd);
  auto n = std::ranges::distance(v.begin(), p);
  assert(n == 2);
}

// rules: SLV-48
// expect: silver: assuming
void tail() {
  const std::vector<int> v{3, 4, 1, 2};
  auto r = std::ranges::find_last_if(v, odd);
  auto a = r.begin();
  auto b = r.end();
  assert(a == v.begin() + 2 && b == v.end());
}

// rules: SLV-48
// expect: silver: assuming
void absent() {
  const std::vector<int> v{3, 4, 1, 2};
  auto r = std::ranges::find_last(v, 7);
  assert(r.empty());
}

// rules: SLV-48
// expect: silver: assuming
void raw() {
  const int a[] = {2, 4, 5};
  auto n = std::ranges::count_if(a, odd);
  auto found = std::ranges::contains(a, 5);
  assert(n == 1 && found);
}

// rules: SLV-48
// expect: silver: assuming
void sliced() {
  const std::vector<int> v{2, 1, 4};
  std::span<const int> s(v);
  auto hit = std::ranges::any_of(s, odd);
  assert(hit);
}

// rules: SLV-48
// expect: stone: not silver: assertion
void wrong() {
  const std::vector<int> v{1, 2, 3};
  auto n = std::ranges::count_if(v, Above{1});
  assert(n == 1);
}
