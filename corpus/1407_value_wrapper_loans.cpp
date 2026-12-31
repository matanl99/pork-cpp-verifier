// STN-62. Assemble both loans in place, so no constructor call
// sees the container and its element together.
// std-trust: builtin
#include <expected>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>
#include <vector>

struct Edit {
  std::vector<int>* target;
  int* slot;
};

// rules: STN-62
// expect: stone: assuming std::vector
inline int apply_edit(Edit& e) {
  if (e.target && e.slot) {
    e.target->push_back(4);
    *e.slot = 3;
  }
  return 0;
}

using Maybe = std::optional<Edit>;

// rules: STN-62
// expect: stone: type std::optional, type std::vector
inline int apply_maybe(Maybe box) {
  return box ? apply_edit(*box) : 0;
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call
int same_maybe(std::vector<int>& v) {
  if (v.empty()) return 0;
  Maybe box = Edit{nullptr, nullptr};
  int* ptr = &v[0];
  box->slot = ptr;
  box->target = &v;
  return apply_maybe(box);
}

using Pair = std::pair<Edit, int>;

// rules: STN-62
// expect: stone: type std::pair, type std::vector
inline int apply_pair(Pair& box) {
  if (box.first.target && box.first.slot) {
    box.first.target->push_back(4);
    *box.first.slot = 3;
  }
  return 0;
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call
int same_pair(std::vector<int>& v) {
  if (v.empty()) return 0;
  Pair box{};
  int* ptr = &v[0];
  box.first.slot = ptr;
  box.first.target = &v;
  return apply_pair(box);
}

using Tuple = std::tuple<std::vector<int>*, int*>;

// rules: STN-62
// expect: stone: type std::tuple, type std::vector
inline int apply_tuple(Tuple& box) {
  auto* target = std::get<0>(box);
  int* slot = std::get<1>(box);
  if (target && slot) {
    target->push_back(4);
    *slot = 3;
  }
  return 0;
}

// rules: STN-62
// expect: not-stone
int same_tuple(std::vector<int>& v) {
  if (v.empty()) return 0;
  Tuple box{};
  std::get<0>(box) = &v;
  std::get<1>(box) = &v[0];
  return apply_tuple(box);
}

// Even a call that only appends must check both loans in the operand.
using Choice = std::variant<Edit, int>;

// rules: STN-62
// expect: stone: type std::variant, type std::vector
inline int apply_choice(Choice& box) {
  if (box.index() != 0) return 0;
  auto* target = std::get<0>(box).target;
  if (target) target->push_back(4);
  return 0;
}

// rules: STN-62
// expect: not-stone: loans: operand 1 of the call
int same_choice(std::vector<int>& v) {
  if (v.empty()) return 0;
  Choice box{};
  auto* edit = std::get_if<Edit>(&box);
  if (!edit) return 0;
  edit->target = &v;
  edit->slot = &v[0];
  return apply_choice(box);
}

using Result = std::expected<int, Edit>;

// rules: STN-62
// expect: stone: type std::expected, type std::vector
inline int apply_result(Result& box) {
  if (box) return 0;
  auto* target = box.error().target;
  int* slot = box.error().slot;
  if (target && slot) {
    target->push_back(4);
    *slot = 3;
  }
  return 0;
}

// rules: STN-62
// expect: not-stone
int same_result(std::vector<int>& v) {
  if (v.empty()) return 0;
  Edit empty{};
  Result box{std::unexpect, empty};
  box.error().target = &v;
  box.error().slot = &v[0];
  return apply_result(box);
}

// rules: STN-62
// expect: stone: type std::optional, type std::vector
int separate(std::vector<int>& v, std::vector<int>& w) {
  if (w.empty()) return 0;
  Maybe box = Edit{nullptr, nullptr};
  box->target = &v;
  box->slot = &w[0];
  return apply_maybe(box);
}
