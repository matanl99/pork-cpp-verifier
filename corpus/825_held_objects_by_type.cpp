// STN-239: what a parameter holds in its loan fields (pointers, references,
// std::reference_wrapper) is an object of the types they refer to. It is
// another object outside the function, or lies in it, only when one type
// reaches the other.
// std-trust: builtin

#include <functional>
#include <string_view>
#include <vector>

struct Item {
  int n = 0;
  std::vector<int> xs;
};
struct Other {
  std::vector<int> ys;
};
struct Box {
  Other o;
};
struct Node {
  std::vector<Node*> kids;
  int n = 0;
};
struct Mixed {
  Box* b = nullptr;
  std::string_view s;
};

// An Item does not lie in an Other, nor an Other in an Item.
// rules: STN-239
// expect: stone: assuming
int other_type(std::vector<std::reference_wrapper<Item>>& v, Other& o) {
  if (v.empty() || o.ys.empty()) return 0;
  const int& y = o.ys[0];
  v[0].get().xs.clear();
  return y;
}

// The Items the pointers point to are not the vector's own storage.
// rules: STN-239
// expect: stone: assuming
void through_pointers(std::vector<Item*>& v) {
  for (Item* p : v)
    if (p != nullptr) p->xs.push_back(1);
}

// rules: STN-239
// expect: not-stone: loans: changes 'what 'v' holds[*]' while 'x' borrows 'it.xs[*]'
int same_type(std::vector<std::reference_wrapper<Item>>& v, Item& it) {
  if (v.empty() || it.xs.empty()) return 0;
  const int& x = it.xs[0];
  v[0].get().xs.clear();
  return x;
}

// A Box holds an Other: o may be the one in v[0].
// rules: STN-239
// expect: not-stone: loans: changes 'what 'v' holds[*]' while 'y' borrows 'o.ys[*]'
int outer_type(std::vector<std::reference_wrapper<Box>>& v, Other& o) {
  if (v.empty() || o.ys.empty()) return 0;
  const int& y = o.ys[0];
  v[0].get().o.ys.clear();
  return y;
}

// rules: STN-239
// expect: not-stone: loans: changes 'what 'v' holds[*]' while 'y' borrows 'b.o.ys[*]'
int inner_type(std::vector<std::reference_wrapper<Other>>& v, Box& b) {
  if (v.empty() || b.o.ys.empty()) return 0;
  const int& y = b.o.ys[0];
  v[0].get().ys.clear();
  return y;
}

// A kid may be n itself.
// rules: STN-239
// expect: not-stone: loans: changes 'what 'n' holds[*].kids' while the range-for iterator borrows 'n.kids[*]'
void own_kids(Node& n) {
  for (Node* p : n.kids)
    if (p != nullptr) p->kids.clear();
}

// A view among the loan fields: m may hold anything.
// rules: STN-239
// expect: not-stone: loans: changes 'what 'm' holds[*].o.ys' while 'y' borrows 'o.ys[*]'
int mixed_fields(Mixed& m, Other& o) {
  if (m.b == nullptr || o.ys.empty()) return 0;
  const int& y = o.ys[0];
  m.b->o.ys.clear();
  return y;
}

// rules: STN-239
// expect: not-stone: loans: changes 'what 'w' holds[*]' while 'y' borrows 'what 'v' holds[*].ys[*]'
int two_holders_same(std::vector<std::reference_wrapper<Other>>& v, std::vector<std::reference_wrapper<Other>>& w) {
  if (v.empty() || w.empty() || v[0].get().ys.empty()) return 0;
  const int& y = v[0].get().ys[0];
  w[0].get().ys.clear();
  return y;
}

// rules: STN-239
// expect: stone: assuming
int two_holders_apart(std::vector<std::reference_wrapper<Other>>& v, std::vector<std::reference_wrapper<Node>>& w) {
  if (v.empty() || w.empty() || v[0].get().ys.empty()) return 0;
  const int& y = v[0].get().ys[0];
  w[0].get().kids.clear();
  return y;
}

// *this holds Others; its own vector of ints is no part of one.
class Keeper {
 public:
  // rules: STN-239
  // expect: stone: assuming
  int clear_all() {
    if (count_.empty()) return 0;
    const int& c = count_[0];
    for (Other* p : items_)
      if (p != nullptr) p->ys.clear();
    return c;
  }

 private:
  std::vector<Other*> items_;
  std::vector<int> count_;
};
