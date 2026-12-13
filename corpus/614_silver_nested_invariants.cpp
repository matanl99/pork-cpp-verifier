// pork-args: --silver
//
// SLV-19: a type invariant holds for every object of the type a function
// gets, wherever it is: in a field, an element of a std::array or a
// std::vector, the value of an engaged std::optional. It is assumed on
// entry, and checked wherever the function hands such an object back
// (T& parameters, *this, the result) and at every call, like the invariant
// of a parameter itself.

// std-trust: builtin
#include <array>
#include <optional>
#include <pork/annotations.hpp>
#include <vector>

namespace nested {

class Level {
 public:
  // rules: SLV-19
  // expect: silver
  explicit Level(int v) : v_(v) { PORK_PRE(v >= 1 && v <= 500); }
  // rules: SLV-19
  // expect: silver
  int get() const { return v_; }
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(v_ >= 1 && v_ <= 500);

 private:
  int v_;
};

struct Reading {
  Level level;
  int sensor;
};

// rules: SLV-19
// expect: silver
int scaled(const Level& l) { return l.get() * 4000; }

// rules: SLV-19
// expect: silver
int scaled_field(const Reading& r) { return r.level.get() * 4000; }

// rules: SLV-19
// expect: silver: assuming type std::array
int total(const std::array<Level, 8>& levels) {
  int s = 0;
  for (const Level& l : levels) s += l.get();
  return s * 500;
}

// rules: SLV-19
// expect: silver: assuming std::vector size <= 16
int first_scaled(const std::vector<Level>& levels) {
  PORK_PRE(!levels.empty());
  return levels[0].get() * 4000;
}

// rules: SLV-19
// expect: silver: assuming std::optional
int scaled_or_zero(const std::optional<Level>& l) { return l ? l->get() * 4000 : 0; }

struct Gauge {
  int v;
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(v >= 0 && v <= 9);
};

struct Panel {
  Gauge g;
  void raise();
  void raise_any();
};

// rules: SLV-19
// expect: silver
void set_top(Panel& p) { p.g.v = 9; }

// A field written past the invariant: caught on exit.
// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside 'p' on exit from 'nested::set_past'
void set_past(Panel& p) { p.g.v = 10; }

// rules: SLV-19
// expect: silver
void Panel::raise() {
  if (g.v < 9) g.v += 1;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside '*this' on exit from 'nested::Panel::raise_any'
void Panel::raise_any() { g.v += 1; }

// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside 'gs' on exit from 'nested::clear_first'
void clear_first(std::vector<Gauge>& gs) {
  if (!gs.empty()) gs[0].v = -1;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside 'gs' on exit from 'nested::add_wrong'
void add_wrong(std::vector<Gauge>& gs) {
  if (gs.size() < 4) gs.push_back(Gauge{12});
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside 'g' on exit from 'nested::overfill'
void overfill(std::optional<Gauge>& g) {
  if (g) g->v = 20;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside 'the result' on exit from 'nested::make_panel'
Panel make_panel() { return Panel{Gauge{30}}; }

// rules: SLV-19
// expect: silver
int ratio(const Panel& p) { return 90 / (p.g.v + 1); }

// The call hands over an object that breaks it: caught at the call.
// rules: SLV-19
// expect: stone: not silver: invariant of 'nested::Gauge' inside 'p' on entry to 'nested::ratio'
int ratio_of_broken() {
  Panel p{Gauge{-1}};
  return ratio(p);
}

}  // namespace nested
