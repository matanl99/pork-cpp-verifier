// STN-21: an aggregate initialization ([dcl.init.aggr]) of an argument or
// of the whole initialiser binds a reference member to what an accessor
// returns, as a `T&` parameter does: `k(v, Hold{w[0]})` is `k(v, w[0])`.
// The accessor changes nothing; the loan model follows the reference
// member, so the forms where the element is in the other argument stay
// rejected.

// std-trust: builtin

#include <string>
#include <vector>

struct Hold {
  int& r;
};

// rules: STN-21
// expect: stone: assuming
int write_both(std::vector<int>& a, Hold b) {
  a[0] = 2;
  b.r = 1;
  return 0;
}

// rules: STN-21
// expect: stone: assuming
int distinct(std::vector<int>& v, std::vector<int>& w) { return write_both(v, Hold{w[0]}); }

// rules: STN-21
// expect: not-stone: loans: operands 'v' and 'v[*]' of the call to 'write_both' may be the same object and one is changed
int same(std::vector<int>& v) { return write_both(v, Hold{v[0]}); }

struct Nest {
  Hold h;
  int n;
};

// rules: STN-21
// expect: stone: assuming
int write_nested(std::vector<int>& a, Nest b) {
  a[0] = 2;
  b.h.r = 1;
  return b.n;
}

// rules: STN-21
// expect: stone: assuming
int nested(std::vector<int>& v, std::vector<int>& w) { return write_nested(v, Nest{Hold{w[0]}, 1}); }

struct CharHold {
  char& c;
};

// rules: STN-21
// expect: stone: assuming
int grow(std::string& a, CharHold b) {
  a.push_back('x');
  b.c = 'y';
  return 0;
}

// rules: STN-21
// expect: stone: assuming
int text_distinct(std::string& s, std::string& t) { return grow(s, CharHold{t[0]}); }

// rules: STN-21
// expect: not-stone: loans: operands 's' and 's[*]' of the call to 'grow' may be the same object and one is changed
int text_same(std::string& s) { return grow(s, CharHold{s[0]}); }

struct Two {
  int& a;
  int& b;
};

// rules: STN-21
// expect: stone
int write_two(Two t) {
  t.a = 1;
  t.b = 2;
  return 0;
}

// rules: STN-21
// expect: stone: assuming
int declared(std::vector<int>& v, std::vector<int>& w) {
  Two t{v[0], w[0]};
  return write_two(t);
}

// rules: STN-21
// expect: not-stone: loans: changes 'v' while 't' borrows 'v[*]' and is used later
int invalidated(std::vector<int>& v) {
  Two t{v[0], v[1]};
  v.push_back(1);
  return write_two(t);
}

// Two calls with side effects stay rejected.
// rules: STN-21
// expect: not-stone: side effect inside expression
int two_calls(std::vector<int>& v, std::vector<int>& w) {
  return write_both(v, Hold{w[0]}) + write_both(w, Hold{v[0]});
}

// The callee does not check the fields of one parameter against each
// other, so a reference to the container next to its element would let it
// invalidate the element: an accessor passes only beside numbers.
struct ContainerAndElement {
  std::vector<int>& a;
  int& e;
};

// rules: STN-21
// expect: stone: assuming
int grow_then_write(ContainerAndElement h) {
  h.a.push_back(1);
  h.e = 2;
  return 0;
}

// rules: STN-21
// expect: not-stone: side effect inside expression
int element_beside_container(std::vector<int>& w) { return grow_then_write(ContainerAndElement{w, w[0]}); }

// rules: STN-21
// expect: not-stone: side effect inside expression
int element_beside_other_name(std::vector<int>& w) {
  auto& x = w;
  ContainerAndElement h{x, w[0]};
  return grow_then_write(h);
}

// The accessor gives the container; an int& beside it may be its element.
// rules: STN-21
// expect: not-stone: side effect inside expression
int container_beside_element(std::vector<std::vector<int>>& vv) {
  int& e = vv[0][0];
  return grow_then_write(ContainerAndElement{vv[0], e});
}
