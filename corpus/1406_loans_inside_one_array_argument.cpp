// One argument that holds a loan of a container and a loan into its
// elements, given to a call that can change the container through it, is
// rejected also when the pointers lie in an array field, an array of
// arrays or a std::array (STN-62, G3; 1134 and 1403 show value fields).
// std-trust: builtin
#include <array>
#include <vector>

struct P {
  std::vector<int>* items;
  int* item;
};

// rules: STN-62
// expect: stone: assuming std::vector
inline int write_p(P& o) {
  if (o.items && o.item) {
    o.items->push_back(1);
    *o.item = 2;
  }
  return 0;
}

struct InArray {
  P a[1];
};
struct InGrid {
  P a[1][1];
};
struct InStdArray {
  std::array<P, 1> a;
};

// rules: STN-62
// expect: stone: assuming std::vector
inline int write_array(InArray o) { return write_p(o.a[0]); }

// rules: STN-62
// expect: stone: assuming std::vector
inline int write_grid(InGrid o) { return write_p(o.a[0][0]); }

// rules: STN-62
// expect: stone: assuming std::array
inline int write_std_array(std::array<P, 1> o) { return write_p(o[0]); }

// rules: STN-62
// expect: stone: assuming std::array
inline int write_std_array_field(InStdArray o) { return write_p(o.a[0]); }

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_array' holds 'w' and 'w[*]'
int array_field(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_array(InArray{{P{&w, e}}});
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_grid' holds 'w' and 'w[*]'
int grid_field(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_grid(InGrid{{{P{&w, e}}}});
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_std_array' holds 'w' and 'w[*]'
int std_array(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_std_array({P{&w, e}});
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call to 'write_std_array_field' holds 'w' and 'w[*]'
int std_array_field(std::vector<int>& w) {
  if (w.empty()) return 0;
  int* e = &w[0];
  return write_std_array_field(InStdArray{{P{&w, e}}});
}

// Two vectors: no loan of one is inside the other.
// rules: STN-62
// expect: stone: assuming std::array
int two_vectors(std::vector<int>& w, std::vector<int>& v) {
  if (v.empty()) return 0;
  int* e = &v[0];
  return write_std_array({P{&w, e}});
}
