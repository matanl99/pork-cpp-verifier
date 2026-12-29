// std-trust: builtin
#include <initializer_list>
#include <pork/annotations.hpp>

using Input = std::initializer_list<int>;

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int sum(Input xs) {
  PORK_DEPENDS_RESULT(xs);
  int result = 0;
  for (int value : xs) result += value;
  return result;
}

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int selected(Input xs, int threshold) {
  PORK_DEPENDS_RESULT(xs, threshold);
  int result = 0;
  for (const int& value : xs)
    if (value > threshold) result = value;
  return result;
}

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int first(Input xs, int fallback) {
  PORK_DEPENDS_RESULT(xs, fallback);
  return xs.size() > 0 ? *xs.begin() : fallback;
}

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int count(Input xs) {
  PORK_DEPENDS_RESULT(xs);
  return static_cast<int>(xs.size());
}

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int through_call(Input xs, int fallback) {
  PORK_DEPENDS_RESULT(xs, fallback);
  return first(xs, fallback);
}

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int guarded(Input xs) {
  PORK_DEPENDS_RESULT(xs);
  return xs.size() > 0 ? *xs.begin() : -1;
}

// rules: STN-71, BRZ-2
// expect: bronze: assuming std::initializer_list
int loop_count(Input xs) {
  PORK_DEPENDS_RESULT(xs);
  int result = 0;
  for (int item : xs) {
    if (item != 0) ++result;
  }
  return result;
}

// rules: STN-89
// expect: not-stone: loans: dereferences a pointer, which may be null
int unguarded(Input xs) { return *xs.begin(); }

// rules: BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on xs
// expect-violation
int omitted_list(Input xs) {
  PORK_DEPENDS_RESULT();
  int result = 0;
  for (int item : xs) result += item;
  return result;
}

// rules: BRZ-2, BRZ-6
// expect: stone: not bronze: the result depends on fallback
// expect-violation
int omitted_branch(Input xs, int fallback) {
  PORK_DEPENDS_RESULT(xs);
  return xs.size() > 0 ? *xs.begin() : fallback;
}
