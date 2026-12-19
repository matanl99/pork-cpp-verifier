// pork-args: --silver
//
// Type invariants of what a context reference reaches, and after a call
// through a port (SLV-19, SLV-34): assumed on entry and after the new values
// a dispatching call gives, because every function checks them on exit, also
// through a const object and through a pointer.

#include <pork/annotations.hpp>

struct Range {
  int lo;
  int hi;
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(lo <= hi && lo >= -1000 && hi <= 1000);
};

struct Port {
  // rules: SLV-34
  // expect: silver
  virtual void tick() = 0;
  // rules: STN-8, STN-50
  // expect: silver
  virtual ~Port() = default;
};

// rules: SLV-37
// expect: stone
PORK_INTERFACE_CONTRACT void tick(Port& self) {}

struct Widen : Port {
  Range& r;
  // rules: SLV-19
  // expect: silver
  explicit Widen(Range& x) : r(x) {}
  // The proof against the contract assumes the invariant of what r reaches.
  // rules: SLV-19, SLV-34
  // expect: silver
  void tick() override {
    if (r.hi < 1000) r.hi = r.hi + 1;
  }
};

struct Holder {
  Port& port;
  Range& range;
};

// rules: SLV-19
// expect: silver
int width_of(const Holder& h) { return h.range.hi - h.range.lo; }

// After the port's call the range has new values that keep the invariant.
// rules: SLV-19, SLV-34
// expect: silver: assuming dispatch Port::tick
int width_after(Holder& h) {
  h.port.tick();
  return h.range.hi - h.range.lo;
}

// rules: SLV-19, SLV-34
// expect: silver: assuming dispatch Port::tick
int width_param(Port& p, Range& r) {
  p.tick();
  return r.hi - r.lo;
}

// rules: SLV-19
// expect: stone: not silver: invariant of 'Range' inside 'h' on exit from 'break_const'
void break_const(const Holder& h) {
  if (h.range.hi < 1000) h.range.lo = h.range.hi + 1;
}

// rules: SLV-19, SLV-50
// expect: stone: not silver: invariant of the object behind 'p' on exit from 'break_through'
void break_through(Range* p) {
  if (p != nullptr && p->hi < 1000) p->lo = p->hi + 1;
}

// rules: SLV-19, SLV-50
// expect: silver
void keep_through(Range* p) {
  if (p != nullptr && p->hi < 1000) p->hi = p->hi + 1;
}
