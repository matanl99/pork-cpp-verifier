// pork-args: --silver
//
// Kontrollerna för std::optional och std::vector står vid användningen också
// när objektet inte är en väg (en pekare som avrefereras, ett returvärde), så
// att fyndet får källraden (SLV-13, SLV-14), och p->has_value() genom en pekare
// översätts, liksom andra anrop genom en pekare till en modellerad std-typ
// (fallen kom från stödmatrisens egenskapsprov, 2026-12-05).

#include <array>
#include <optional>
#include <string>
#include <vector>

// rules: SLV-14
// expect: stone: not silver: precondition of 'std::optional::operator*': has_value() at 328_silver_check_line.cpp:16
int deref_through_pointer() { const std::optional<int> o; const std::optional<int>* p = &o; return **p; }

// rules: SLV-14
// expect: silver: assuming
int checked_through_pointer(const std::optional<int>* p) {
  if (p == nullptr || !p->has_value()) return 0;
  return **p;
}

// rules: SLV-23
// expect: silver: assuming
inline std::optional<int> pick(bool b) {
  if (b) return 3;
  return std::nullopt;
}

// rules: SLV-14
// expect: stone: not silver: std::optional::value throws std::bad_optional_access: !has_value() at 328_silver_check_line.cpp:35
int value_of_result(bool b) {
  return pick(b).value();
}

// rules: SLV-13
// expect: silver: assuming
inline std::vector<int> some(bool b) {
  std::vector<int> v;
  if (b) v.push_back(1);
  return v;
}

// rules: SLV-13
// expect: stone: not silver: precondition of 'std::vector::front': !empty() at 328_silver_check_line.cpp:49
int front_of_result(bool b) {
  return some(b).front();
}

// rules: SLV-13
// expect: stone: not silver: precondition of 'std::vector::operator[]': index < size() at 328_silver_check_line.cpp:55
int index_of_result(bool b, unsigned i) {
  return some(b)[i];
}


// rules: SLV-13
// expect: silver: assuming
unsigned long size_through_pointer(const std::vector<int>* p) {
  if (p == nullptr || p->empty()) return 0;
  return p->size() + static_cast<unsigned long>((*p)[0] > 0);
}

// rules: SLV-13
// expect: silver: assuming
unsigned long length_through_pointer(const std::string* s) {
  if (s == nullptr) return 0;
  return s->size();
}

// rules: SLV-44
// expect: silver: assuming
long array_through_pointer(const std::array<short, 3>* a) {
  if (a == nullptr) return 0;
  return static_cast<long>((*a)[1]) + static_cast<long>(a->size()) + a->back();
}
