// pork-args: --silver
// std-trust: builtin
// SLV-187: naming a std::initializer_list in PORK_DEPENDS_RESULT or
// PORK_DEPENDS is no use of the list: the annotation is not translated.
#include <initializer_list>

#include <pork/annotations.hpp>

// rules: SLV-187, BRZ-1
// expect: silver: assuming std::initializer_list size <= 16
int how_many(std::initializer_list<int> values) {
  PORK_DEPENDS_RESULT(values);
  return static_cast<int>(values.size());
}

// rules: SLV-187, BRZ-1
// expect: silver: assuming std::initializer_list size <= 16
void how_many_into(std::initializer_list<int> values, int& out) {
  PORK_DEPENDS(out, values);
  out = static_cast<int>(values.size());
}

// Passed on to a function of the program.
// rules: SLV-187
// expect: silver: assuming std::initializer_list size <= 16
int counted(std::initializer_list<int> values) { return static_cast<int>(values.size()); }

// rules: SLV-187, BRZ-1
// expect: silver: assuming std::initializer_list size <= 16
int counted_on(std::initializer_list<int> values) {
  PORK_DEPENDS_RESULT(values);
  return counted(values);
}

// --- Still a finding or a refusal ---

// The annotation does not hide a run-time error.
// rules: SLV-187, BRZ-1
// expect: bronze: not silver (error): arithmetic overflow on signed *
int scaled(std::initializer_list<int> values) {
  PORK_DEPENDS_RESULT(values);
  return static_cast<int>(values.size()) * 1000000000;
}
