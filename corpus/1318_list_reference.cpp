// std-trust: builtin
#include <initializer_list>
using Numbers = std::initializer_list<int>;

// rules: STN-71
// expect: stone: assuming std::initializer_list
int count_items(const Numbers& xs) { return static_cast<int>(xs.size()); }

// rules: STN-71
// expect: stone: assuming std::initializer_list
int add_items(const Numbers& xs) {
  int total = 0;
  for (int item : xs) total += item;
  return total;
}

// rules: STN-71
// expect: stone: assuming std::initializer_list
int rest(const Numbers& xs) {
  auto copy = xs;
  return static_cast<int>(copy.size());
}

// rules: STN-71
// expect: stone: assuming std::initializer_list
int empty() { return count_items({}); }

// rules: STN-71
// expect: stone: assuming std::initializer_list
int braced() { return add_items({2, 4}); }

// rules: STN-71
// expect: stone: assuming std::initializer_list
int bound() {
  const Numbers xs{1, 2};
  return count_items(xs);
}

// rules: STN-71
// expect: stone: assuming std::initializer_list
int guarded(const Numbers& xs) { return xs.size() > 0 ? *xs.begin() : -1; }

// rules: STN-71, STN-62
// expect: stone: assuming std::initializer_list
const int* first_item(const Numbers& xs) { return xs.size() > 0 ? xs.begin() : nullptr; }

// rules: STN-71, STN-62
// expect: not-stone: loans: 'saved' borrows a temporary
int escaped() {
  const int* saved = first_item({1, 2});
  return saved ? *saved : -1;
}

// rules: STN-71, STN-62
// expect: not-stone: loans: returns a loan
const int* outlive() {
  const Numbers xs{3, 5};
  return first_item(xs);
}

// rules: STN-71
// expect: not-stone
Numbers leak_copy(const Numbers& xs) { return xs; }

// rules: STN-71
// expect: not-stone
int mutable_ref(Numbers& xs) { return static_cast<int>(xs.size()); }

// rules: STN-71
// expect: not-stone: loans: dereferences a pointer, which may be null
int unchecked(const Numbers& xs) { return *xs.begin(); }

// rules: STN-71
// expect: not-stone
void rebind(const Numbers& xs) {
  auto copy = xs;
  copy = {7};
}

// rules: STN-71
// expect: not-stone
void mutate(const Numbers& xs) { const_cast<Numbers&>(xs) = {}; }

// rules: STN-71
// expect: not-stone
int pointer_elements(const std::initializer_list<int*>& xs) { return static_cast<int>(xs.size()); }

// rules: STN-71
// expect: not-stone
auto saved_capture(const Numbers& xs) { return [&xs] { return xs.size(); }; }

// rules: STN-71, STN-89
// expect: stone: assuming std::initializer_list
int via_copy(const Numbers& xs) {
  const auto copy = xs;
  return copy.size() > 0 ? *copy.begin() : 0;
}

// rules: STN-71, STN-62
// expect: stone: assuming std::initializer_list
const int* copy_pointer(const Numbers& xs) {
  const auto copy = xs;
  return copy.begin();
}

// rules: STN-71, STN-62
// expect: not-stone: loans: 'saved' borrows a temporary
int escaped_copy() {
  const int* saved = copy_pointer({4, 8});
  return saved ? *saved : -1;
}

// rules: STN-71, STN-89
// expect: not-stone
int read_empty() {
  const Numbers none{};
  return *none.begin();
}

// rules: STN-71
// expect: not-stone
void alias_write(const Numbers& xs) {
  auto copy = xs;
  Numbers& alias = copy;
  alias = {};
}

// rules: STN-71
// expect: not-stone
int nested_list(const std::initializer_list<Numbers>& rows) { return static_cast<int>(rows.size()); }

// rules: STN-71
// expect: not-stone
int rvalue(Numbers&& xs) { return static_cast<int>(xs.size()); }
