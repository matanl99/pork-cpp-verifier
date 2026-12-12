// STN-167: a cast to a std container's iterator type, and a braced
// initializer, are judged by their operand, as an assignment is. Spelling
// `&x` as an iterator in a static_cast or a functional cast does not make
// it a position in a container; stepping it twice from a single int is
// undefined ([expr.add]/4).
// std-trust: builtin
#include <array>

using Slot = std::array<int, 4>::iterator;

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int named_cast_one_past() {
  int tally = 0;
  Slot p = static_cast<Slot>(&tally);
  ++p;
  return tally;
}

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int named_cast_far() {
  int tally = 0;
  Slot p = static_cast<Slot>(&tally);
  p += 2;
  return tally;
}

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int named_cast_read() {
  int tally = 0;
  Slot p = static_cast<Slot>(&tally);
  return *p;
}

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int functional_cast_far() {
  int tally = 0;
  Slot p = Slot(&tally);
  p += 2;
  return tally;
}

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int braced_far() {
  int tally = 0;
  Slot p{&tally};
  p += 2;
  return tally;
}

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int braced_cast_far() {
  int tally = 0;
  Slot p = Slot{&tally};
  p += 2;
  return tally;
}

// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int assigned_cast_far() {
  int tally = 0;
  Slot p{};
  p = static_cast<Slot>(&tally);
  p += 2;
  return tally;
}

// No variable: the cast is stepped where it stands.
// rules: STN-167
// expect: not-stone: a pointer that is not a container's iterator becomes one (pointer arithmetic)
int cast_in_place(int& tally) { return *(static_cast<Slot>(&tally) + 2); }

// A cast of a real iterator, or of a null pointer, is still an iterator.
// rules: STN-167
// expect: stone: assuming
int cast_of_begin(std::array<int, 4>& a) {
  Slot p = static_cast<Slot>(a.begin());
  ++p;
  return p == a.end() ? 0 : 1;
}

// rules: STN-167
// expect: stone: assuming
bool braced_begin(std::array<int, 4>& a) {
  Slot p{a.begin()};
  Slot q = static_cast<Slot>(nullptr);
  return p != q;
}
