// pork-args: --silver
// The generated nested invariant reads the reference even when neither
// the function body nor the enclosing predicate mentions it.
#include <pork/annotations.hpp>

struct Part {
  int level;
  // rules: SLV-19
  // expect: silver
  PORK_INVARIANT(level >= 0);
};

struct Linked {
  Part& part;
  int phase;
  // rules: SLV-19, SLV-36, SLV-98
  // expect: silver
  PORK_INVARIANT(phase >= 0);
};

// rules: SLV-19, SLV-36
// expect: silver
void set_link(Linked& l) { l.part.level = 3; }

// rules: SLV-19, SLV-98
// expect: silver
int read_phase(const Linked& l) { return l.phase; }

// A const context still allows writes through its reference.
// rules: SLV-19, SLV-36
// expect: stone: not silver: invariant of 'Part' inside 'l' on exit from 'damage'
void damage(const Linked& l) { l.part.level = -1; }

// rules: SLV-19, SLV-98
// expect: stone: not silver: invariant of 'Linked' on exit from 'bad_phase'
void bad_phase(Linked& l) { l.phase = -1; }

// A field on either side of the reference can be part of the path.
struct Pair { Part part; };
struct Nest {
  const Pair& pair;
  int tag;
  // rules: SLV-19, SLV-36, SLV-98
  // expect: silver
  PORK_INVARIANT(tag >= 0);
};

struct Box { Linked link; };

// rules: SLV-19, SLV-98
// expect: silver
int read_box(const Box& box) { return 1; }

// rules: SLV-19, SLV-50, SLV-98
// expect: silver
int read_pointer(Linked* p) { return p == nullptr ? 0 : p->phase; }

struct Base { Part& part; };
struct Derived : Base {
  int count;
  // rules: SLV-19, SLV-36, SLV-98
  // expect: silver
  PORK_INVARIANT(count >= 0);
};
