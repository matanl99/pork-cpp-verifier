// pork-args: --silver
//
// SLV-19: a type invariant that calls a method of its object. The method
// assumes the invariants of the objects inside (a field, the elements of a
// std::array), so the invariant assumes them too: where it is assumed or
// checked they come first. A function that breaks one inside is still found.
// The same holds where such a type is itself inside another: a field, an
// element, the value of a std::optional, the object behind a pointer.

// std-trust: builtin
#include <array>
#include <optional>
#include <pork/annotations.hpp>

namespace inv_method {

struct Part {
  int level{1};
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(level >= 0 && level <= 20);
};

struct Whole {
  Part one{};
  std::array<Part, 4> rest{};
  int phase{1};
  bool sane() const;
  // rules: SLV-19
  // expect: silver: assuming std::array
  PORK_INVARIANT(sane());
};

// rules: SLV-19
// expect: silver: assuming std::array
bool Whole::sane() const { return phase >= 1 && phase <= 999 && one.level + rest[0].level <= 40; }

struct Inline {
  Part one{};
  int phase{1};
  // rules: SLV-19
  // expect: silver
  bool sane() const { return phase >= 1 && phase <= 999; }
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(sane());
};

// rules: SLV-19
// expect: silver: assuming std::array
int sum(const Whole& w) { return w.one.level + w.rest[3].level + w.phase; }

// rules: SLV-19
// expect: silver
int phase_of(const Inline& w) { return w.phase; }

// rules: SLV-19
// expect: silver: assuming type std::array
Whole fine() {
  Whole w;
  w.one.level = 9;
  return w;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'inv_method::Part' inside
Whole broken() {
  Whole w;
  w.one.level = 99;
  return w;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'inv_method::Part' inside
void poke(Whole& w) { w.rest[2].level = -1; }

// rules: SLV-19
// expect: stone: not silver: invariant of 'inv_method::Whole'
void late(Whole& w) { w.phase = 0; }

struct Outer {
  Whole mid{};
  std::array<Inline, 3> more{};
};

// rules: SLV-19
// expect: silver: assuming std::array
int read_outer(const Outer& o) { return o.mid.phase + o.more[1].phase; }

// rules: SLV-19
// expect: silver: assuming std::array
int by_value(Outer o) { return o.mid.one.level + o.more[2].one.level; }

// rules: SLV-19
// expect: silver: assuming std::array
void write_outer(Outer& o) {
  o.mid.phase = 2;
  o.more[0].one.level = 3;
}

// rules: SLV-19
// expect: stone: not silver: invariant of
void write_outer_part(Outer& o) { o.more[1].one.level = 21; }

// rules: SLV-19
// expect: stone: not silver: invariant of
void write_outer_phase(Outer& o) { o.more[2].phase = 0; }

// rules: SLV-19, SLV-50
// expect: silver: assuming type std::array
int through_pointer(Outer* o) { return o == nullptr ? 0 : o->mid.phase; }

// rules: SLV-19, SLV-50
// expect: silver
int inline_pointer(Inline* w) { return w == nullptr ? 0 : w->phase; }

// rules: SLV-19, SLV-50
// expect: stone: not silver: invariant of the object behind 'w'
void break_pointer(Inline* w) {
  if (w != nullptr) w->one.level = -3;
}

// rules: SLV-19
// expect: silver: assuming std::optional
std::optional<Inline> make_optional(int phase) {
  if (phase < 1 || phase > 999) return std::nullopt;
  Inline w;
  w.phase = phase;
  return w;
}

// rules: SLV-19
// expect: stone: not silver: invariant of
std::optional<Inline> make_optional_part(int level) {
  Inline w;
  w.one.level = level;
  return w;
}

}  // namespace inv_method
