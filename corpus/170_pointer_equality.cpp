// == och != mellan råpekare är definierade även för olika objekt ([expr.eq]),
// till skillnad från iteratorer i olika behållare (STN-62).

#include <memory>
#include <vector>

// rules: STN-39, STN-62
// expect: stone
bool same_referent() {
  const unsigned first = 1;
  const unsigned second = 2;
  const unsigned& left = first;
  const unsigned& right = second;
  return &left == &right;
}

// rules: STN-39, STN-62
// expect: stone: assuming
bool same_vector_storage(const std::vector<unsigned>& left, const std::vector<unsigned>& right) {
  return left.data() == right.data();
}

// rules: STN-39, STN-62
// expect: stone: assuming
bool same_owned_object() {
  const auto left = std::make_unique<unsigned>(1);
  const auto right = std::make_unique<unsigned>(2);
  return left.get() != right.get();
}

// Iteratorer i olika behållare: utanför ==:s domän.
// rules: STN-62
// expect: not-stone: loans: compares 'left[*]' with 'right[*]', which are not known to be the same object
bool same_vector_position(const std::vector<unsigned>& left, const std::vector<unsigned>& right) {
  return left.begin() == right.begin();
}
