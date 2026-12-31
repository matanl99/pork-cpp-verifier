// pork-args: --silver
// SLV-46: a base initializer of a base with fields, and the inheriting
// constructor of `using B::B;`. The C struct of the derived class is flat
// (the base's fields first). The base part is built as a B of its own, by
// B's constructor or B's default value, and its fields are copied into the
// derived object. SLV-190: std::make_unique of a class that is not final
// runs its constructor; the owner keeps only that it owns an object.

// std-trust: builtin
#include <cassert>
#include <memory>

#include <pork/annotations.hpp>

struct Account {
  int balance;
  // rules: SLV-39
  // expect: silver
  explicit Account(int start) : balance(start) {}
  // rules: SLV-39
  // expect: silver
  Account() : Account(0) {}
  // rules: SLV-46
  // expect: silver
  int get() const { return balance; }
  // rules: SLV-46
  // expect: silver
  void put(int v) { balance = v; }
};

struct Savings : Account {
  int rate;
  // rules: SLV-46
  // expect: silver
  Savings(int start, int r) : Account(start), rate(r) {}
};

// rules: SLV-46
// expect: silver
int build_and_read() {
  Savings s(40, 2);
  assert(s.balance == 40 && s.rate == 2);
  return s.balance + s.rate;
}

// A base method that writes, on the derived object.
// rules: SLV-46
// expect: silver
int build_and_write() {
  Savings s(1, 2);
  s.put(9);
  assert(s.get() == 9 && s.rate == 2);
  return s.get();
}

// The base part comes from the argument: a real overflow.
// rules: SLV-46
// expect: stone: not silver (error): arithmetic overflow on signed +
int add_one(int start) {
  Savings s(start, 0);
  return s.balance + 1;
}

// Inheriting the base's constructors.
struct Checking : Account {
  // rules: SLV-46
  // expect: silver
  using Account::Account;
};

// rules: SLV-46
// expect: silver
int inherited(int start) {
  Checking c(start);
  assert(c.balance == start);
  return c.get();
}

// A default argument of the inherited constructor: the call gives it.
struct Timer {
  int ticks;
  // rules: SLV-39
  // expect: silver
  explicit Timer(int t, int step = 2) : ticks(t * step) { PORK_PRE(t >= 0 && t < 1000 && step >= 0 && step < 10); }
};
// The inheriting constructor has no precondition of its own: proved alone,
// with any arguments, it may break Timer's.
struct Alarm : Timer {
  // rules: SLV-46
  // expect: stone: not silver (error): precondition of 'Timer::Timer'
  using Timer::Timer;
};

// rules: SLV-46
// expect: silver
int alarm_ticks() {
  Alarm a(3);
  Alarm b(3, 4);
  assert(a.ticks == 6 && b.ticks == 12);
  return a.ticks + b.ticks;
}

// rules: SLV-46
// expect: stone: not silver (error): precondition of 'Timer::Timer'
int alarm_out_of_range() {
  Alarm a(3, 40);
  return a.ticks;
}

// The base's implicit default constructor: its default member initializers.
struct Limits {
  int low = 1;
  int high = 9;
};
struct Range : Limits {
  int step;
  // rules: SLV-46
  // expect: silver
  Range() : Limits(), step(2) {}
};

// rules: SLV-46
// expect: silver
int range_width() {
  Range r;
  assert(r.high - r.low == 8);
  return r.high - r.low + r.step;
}

// `: Corner()` value-initializes the base: its fields are zero.
struct Corner {
  int col;
  int row;
};
struct Cell : Corner {
  int mark;
  // rules: SLV-46
  // expect: silver
  Cell() : Corner(), mark(1) {}
};

// rules: SLV-46
// expect: silver
int cell_at_origin() {
  Cell c;
  assert(c.col == 0 && c.row == 0);
  return c.col + c.row + c.mark;
}

// A polymorphic base: while its constructor runs the object is a Polygon,
// so its virtual call goes to Polygon::count ([class.cdtor]).
struct Polygon {
  int sides;
  // rules: SLV-39
  // expect: silver
  explicit Polygon(int n) : sides(n) {
    // expect-warning: calls virtual 'count' in a constructor; overrides in derived classes are not called (C.82)
    sides = count();
  }
  // rules: SLV-39
  // expect: silver
  virtual ~Polygon() = default;
  // rules: SLV-46
  // expect: silver
  virtual int count() const { return 4; }
};

struct Square final : Polygon {
  // rules: SLV-46
  // expect: silver
  Square() : Polygon(9) {}
  // rules: SLV-46
  // expect: silver
  int count() const override { return 1; }
};

// rules: SLV-46
// expect: silver
int square_sides() {
  Square s;
  assert(s.sides == 4);
  return s.sides;
}

// rules: SLV-46
// expect: stone: not silver (error): assertion 's.sides == 1'
int square_sides_wrong() {
  Square s;
  assert(s.sides == 1);
  return s.sides;
}

// --- std::make_unique of a class that is not final (SLV-190) ---

struct Meter {
  // rules: SLV-190
  // expect: silver
  virtual ~Meter() = default;
  virtual int read() const = 0;
};

#pragma clang diagnostic ignored "-Wreturn-type"
// rules: SLV-37
// expect: stone
PORK_INTERFACE_CONTRACT int read(const Meter& self) { PORK_POST(int r, r >= 0 && r < 100); }

struct Gauge : Meter {
  int level;
  // rules: SLV-190
  // expect: silver
  explicit Gauge(int l) : level(l) { PORK_PRE(l >= 0 && l < 100); }
  // rules: SLV-38
  // expect: silver
  int read() const override { return level >= 0 && level < 100 ? level : 0; }
};

struct Dial : Meter {
  // rules: SLV-38
  // expect: silver
  int read() const override { return 7; }
};

// rules: SLV-190
// expect: silver: assuming dispatch Gauge::~Gauge, dispatch Meter::read, dispatch Meter::~Meter, std::make_unique
int read_gauge() {
  std::unique_ptr<Meter> m = std::make_unique<Gauge>(40);
  return m->read() + 1;
}

// rules: SLV-190
// expect: silver: assuming dispatch Dial::~Dial, dispatch Meter::read, dispatch Meter::~Meter, std::make_unique
int read_dial() {
  std::unique_ptr<Meter> m = std::make_unique<Dial>();
  return m->read();
}

// The constructor runs: its precondition is checked.
// rules: SLV-190
// expect: stone: not silver (error): precondition of 'Gauge::Gauge'
int read_gauge_out_of_range() {
  std::unique_ptr<Meter> m = std::make_unique<Gauge>(400);
  return m->read();
}
