// One argument that holds a loan of a container and a loan into its
// elements, given to a call that can change the container through it, is
// rejected however deeply the pointer to the container lies in value fields
// or bases of the argument's class (STN-62, G3; 1134 shows one level).
// std-trust: builtin
#include <vector>

struct P {
  std::vector<int>* items;
  int* item;
};
struct L1 { P a; };
struct L2 { L1 a; };
struct L3 { L2 a; };
struct L4 { L3 a; };
struct L5 { L4 a; };
struct L6 { L5 a; };
struct L7 { L6 a; };
struct L8 { L7 a; };

struct FromBase : L7 {};

// rules: STN-62
// expect: stone: assuming std::vector
inline int write_four(L4 o) {
  if (o.a.a.a.a.items && o.a.a.a.a.item) {
    o.a.a.a.a.items->push_back(1);
    *o.a.a.a.a.item = 2;
  }
  return 0;
}

// rules: STN-62
// expect: stone: assuming std::vector
inline int write_eight(L8 o) {
  P& p = o.a.a.a.a.a.a.a.a;
  if (p.items && p.item) {
    p.items->push_back(1);
    *p.item = 2;
  }
  return 0;
}

// rules: STN-62
// expect: stone: assuming std::vector
inline int write_base(FromBase o) {
  P& p = o.a.a.a.a.a.a.a;
  if (p.items && p.item) {
    p.items->push_back(1);
    *p.item = 2;
  }
  return 0;
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_four' holds 'w' and 'w[*]'
int four_deep(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_four(L4{L3{L2{L1{P{&w, e}}}}});
}

// Eight value structs deep: the same.
// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_eight' holds 'w' and 'w[*]'
int eight_deep(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_eight(L8{L7{L6{L5{L4{L3{L2{L1{P{&w, e}}}}}}}}});
}

// Through a base, also deeper than four.
// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_base' holds 'w' and 'w[*]'
int through_base(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_base(FromBase{L7{L6{L5{L4{L3{L2{L1{P{&w, e}}}}}}}}});
}

// Two vectors: no loan of one is inside the other.
// rules: STN-62
// expect: stone: assuming std::vector
int two_vectors(std::vector<int>& w, std::vector<int>& v) {
  if (v.empty()) return 0;
  int* e = &v[0];
  return write_eight(L8{L7{L6{L5{L4{L3{L2{L1{P{&w, e}}}}}}}}});
}
