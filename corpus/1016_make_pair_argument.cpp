// std::make_pair and std::make_tuple build a pair or tuple of copies of
// their arguments: as an argument of another call they change nothing
// (STN-25), as a constructor does. std::tie keeps references, and a copy
// that runs the program's own code may still write.

// std-trust: builtin

#include <functional>
#include <set>
#include <tuple>
#include <utility>
#include <vector>

struct Plain {
  int n;
};

struct Counted {
  int n;
  // rules: STN-1
  // expect: stone
  Counted(int v) : n(v) {}
  // rules: STN-1
  // expect: stone
  Counted(const Counted& o) : n(o.n) {}
  // A copy from a non-const lvalue counts it.
  // rules: STN-1
  // expect: stone
  Counted(Counted& o) : n(o.n) { ++o.n; }
  // rules: STN-1
  // expect: stone
  Counted(Counted&&) = default;
};

// rules: STN-25
// expect: stone: assuming std::make_pair
void push_pair(std::vector<std::pair<int, int>>& v, int a, int b) { v.push_back(std::make_pair(a, b)); }

// rules: STN-25
// expect: stone: assuming std::make_pair
void insert_pair(std::set<std::pair<int, int>>& s, int a, int b) { s.insert(std::make_pair(a, b)); }

// rules: STN-25
// expect: stone: assuming std::make_tuple
void push_tuple(std::vector<std::tuple<int, int, int>>& v, int a, int b) { v.push_back(std::make_tuple(a, b, a)); }

// rules: STN-25
// expect: stone: assuming std::make_pair
void same_twice(std::vector<std::pair<int, int>>& v, int a) { v.push_back(std::make_pair(a, a)); }

// rules: STN-25
// expect: stone: assuming std::make_pair
void push_plain(std::vector<std::pair<Plain, int>>& v, Plain p, int b) { v.push_back(std::make_pair(p, b)); }

// The copy of a Counted lvalue writes it.
// rules: STN-25, STN-20
// expect: not-stone: side effect inside expression: call to 'std::make_pair<Counted &, int &>' modifies its arguments
void push_counted(std::vector<std::pair<Counted, int>>& v, Counted& x, int b) { v.push_back(std::make_pair(x, b)); }
