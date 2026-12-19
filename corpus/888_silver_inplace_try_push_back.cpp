// pork-args: --silver
//
// SLV-147: try_push_back and try_emplace_back of a std::inplace_vector add
// the element when there is room and are true then; their result is only
// tested (STN-240). An argument is a variable, member or literal: it is
// evaluated also when the vector is full, which the model does not do.
//
// std: c++26
// std-trust: builtin

#include <inplace_vector>
#include <stdexcept>

// rules: SLV-147
// expect: silver: assuming
int all_added(int x) {
  std::inplace_vector<int, 3> v;
  int added = 0;
  if (v.try_push_back(x)) added = added + 1;
  if (v.try_push_back(x).has_value()) added = added + 1;
  if (v.try_emplace_back(x)) added = added + 1;
  return 10 / (4 - added) + (v[2] == x ? 0 : 1);
}

// rules: SLV-147
// expect: silver: assuming
int full_is_false(int x) {
  std::inplace_vector<int, 2> v;
  v.try_push_back(x);
  v.try_push_back(x);
  const bool added = v.try_push_back(x).has_value();
  return added ? 1 : 10 / static_cast<int>(v.size());
}

// rules: SLV-147, SLV-6
// expect: stone: not silver: division by zero
int full_size_used(int x) {
  std::inplace_vector<int, 2> v;
  v.try_push_back(x);
  v.try_push_back(x);
  const bool added = v.try_push_back(x).has_value();
  return added ? 1 : 10 / static_cast<int>(v.size() - 2);
}

// rules: SLV-147
// expect: silver: assuming
int thrown_when_full(int x) {
  std::inplace_vector<int, 1> v;
  if (!v.try_push_back(x)) throw std::length_error("full");
  return v[0];
}

// rules: SLV-147
// expect: stone: not silver: cannot translate to C: std::inplace_vector::try_push_back with an argument that is computed (not translated yet)
int computed_argument(int x, int y) {
  std::inplace_vector<int, 1> v;
  v.try_push_back(x);
  return v.try_push_back(10 / y) ? 1 : 0;
}
