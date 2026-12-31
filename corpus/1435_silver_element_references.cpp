// pork-args: --silver --vector-bound=3
// std-trust: builtin
// SLV-36: an element's reference still denotes a live object after
// input setup. Copies can share a target, and other elements can have
// independent targets. Both choices must survive the proof.
#include <array>
#include <span>
#include <vector>
#include <pork/annotations.hpp>

struct Part { int value; };
struct Element { Part& part; };
using Pair = std::array<Element, 2>;

// rules: SLV-36
// expect: silver: assuming std::array
int read_first(const Pair& a) { return a[0].part.value; }

// rules: SLV-36
// expect: silver: assuming std::array
int write_read(const Pair& a) {
  a[1].part.value = 2;
  return 10 / a[1].part.value;
}

// Only sharing makes the denominator zero.
// rules: SLV-36
// expect: stone: not silver: division by zero
int shared(const Pair& a) {
  a[0].part.value = 1;
  a[1].part.value = 0;
  return 10 / a[0].part.value;
}

// Only distinct targets make the denominator zero.
// rules: SLV-36
// expect: stone: not silver: division by zero
int separate(const Pair& a) {
  a[0].part.value = 0;
  a[1].part.value = 2;
  return 10 / a[0].part.value;
}

// rules: SLV-36
// expect: silver
int read_c(const Element (&a)[2]) { return a[1].part.value; }

// rules: SLV-36
// expect: silver: assuming std::array
int nested(const std::array<Pair, 2>& a) { return a[1][1].part.value; }

// rules: SLV-36
// expect: silver: assuming std::vector size <= 3
int read_vec(const std::vector<Element>& v) { return v.empty() ? 0 : v[0].part.value; }

// rules: SLV-36
// expect: silver: assuming std::span size <= 3
int read_span(std::span<const Element> s) { return s.empty() ? 0 : s[0].part.value; }

struct Limit {
  int value;
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(value >= 0);
};
struct Entry { Limit& limit; };
struct Box { std::array<Entry, 2> data; int phase; };

// Only the generated invariant reads the references.
// rules: SLV-19, SLV-36, SLV-98
// expect: silver: assuming type std::array
int read_phase(const Box& box) { return box.phase; }

// rules: SLV-19, SLV-36
// expect: stone: not silver: invariant of 'Limit' inside 'box' on exit from 'damage'
int damage(const Box& box) {
  box.data[1].limit.value = -1;
  return box.data[1].limit.value;
}

// Distinct fields of two elements can share a target too. Until that
// overlap is modeled, an independent pool per field cannot prove this.
struct Double { Part& first; Part& second; };

// rules: SLV-36
// expect: stone: not silver: Silver does not handle the reference field 'first' in elements of 'a' when it may share storage with 'second'
int cross_field(const std::array<Double, 2>& a) {
  a[0].first.value = 2;
  a[1].second.value = 0;
  return 4 / a[0].first.value + a[1].second.value;
}

struct Mixed { Part& ref; Part own; };

// rules: SLV-36
// expect: stone: not silver: Silver does not handle the reference field 'ref' in elements of 'a' when it may refer into the input itself
int into_input(std::array<Mixed, 2>& a) {
  a[0].ref.value = 2;
  a[1].own.value = 0;
  return 4 / a[0].ref.value;
}

struct ReadOnly { const Part& ref; Part own; };

// rules: SLV-36
// expect: stone: not silver: Silver does not handle the reference field 'ref' in elements of 'a' when it may refer into the input itself
int observe_write(std::array<ReadOnly, 2>& a) {
  PORK_PRE(a[0].ref.value == 1);
  a[1].own.value = 0;
  return 4 / (a[0].ref.value == 0 ? 0 : 1);
}


// The same overlap is possible in a single aggregate supplied by a caller.
// rules: SLV-36
// expect: stone: not silver: Silver does not handle the reference field 'first' of 'd' when it may share storage with 'second'
int two_fields(const Double& d) {
  d.first.value = 2;
  d.second.value = 0;
  return 10 / d.first.value;
}

// rules: SLV-36
// expect: stone: not silver: Silver does not handle the reference field 'ref' of 'm' when it may refer into the input itself
int self_ref(Mixed& m) {
  m.ref.value = 2;
  m.own.value = 0;
  return 10 / m.ref.value;
}

// The unrepresentable alias cannot matter when the reference is unused.
// rules: SLV-36, SLV-98
// expect: silver
int read_owned(const Mixed& m) { return m.own.value; }
