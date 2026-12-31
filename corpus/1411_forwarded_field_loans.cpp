// STN-62 (G3). A helper that takes a value field can write through
// the enclosing argument's loans.
// std-trust: builtin
#include <vector>

struct Edit {
  std::vector<int>* target;
  int* item;
};

struct Box { Edit edit; };

// rules: STN-62
// expect: stone: assuming std::vector
inline int apply(Edit& edit) {
  if (edit.target && edit.item) {
    edit.target->push_back(4);
    *edit.item = 3;
  }
  return 0;
}

// rules: STN-62
// expect: stone: assuming std::vector
inline int forward(Box& box) { return apply(box.edit); }

// rules: STN-62
// expect: stone: assuming std::vector
inline int forward_reference(Edit& edit) { return apply(edit); }

struct Outer { Box box; };

// rules: STN-62
// expect: stone: assuming std::vector
inline int forward_twice(Outer& outer) { return forward(outer.box); }

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call
int same_vector(std::vector<int>& v) {
  if (v.empty()) return 0;
  Box box{};
  box.edit.target = &v;
  box.edit.item = &v[0];
  return forward(box);
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call
int same_vector_twice(std::vector<int>& v) {
  if (v.empty()) return 0;
  Outer outer{};
  outer.box.edit.target = &v;
  outer.box.edit.item = &v[0];
  return forward_twice(outer);
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call
int same_vector_direct(std::vector<int>& v) {
  if (v.empty()) return 0;
  Edit edit{};
  edit.target = &v;
  edit.item = &v[0];
  return forward_reference(edit);
}

// rules: STN-62
// expect: stone: assuming std::vector
int different_vectors(std::vector<int>& a, std::vector<int>& b) {
  if (b.empty()) return 0;
  Outer outer{};
  outer.box.edit.target = &a;
  outer.box.edit.item = &b[0];
  return forward_twice(outer);
}
