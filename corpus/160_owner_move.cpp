// Flytt av en klass med bara ägande fält (STN-108): som en std::unique_ptr
// (STN-90). Tillståndet efter flytten är det klassens flyttkonstruktor och
// flyttilldelning lämnar (STN-89), och självflytt avvisas hos anroparen.
#include <utility>
#include <vector>

struct Resource {
  int value;
};

class Owner {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Owner(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Owner() { delete r_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  Owner(Owner&& o) noexcept : r_(std::exchange(o.r_, nullptr)) {}
  // rules: STN-106, STN-108
  // expect: stone: assuming
  Owner& operator=(Owner&& o) noexcept {
    if (this != &o) {
      delete r_;
      r_ = std::exchange(o.r_, nullptr);
    }
    return *this;
  }
  // rules: STN-106
  // expect: stone: requires non-empty 'this->r_'
  int unchecked() const { return r_->value; }
  // rules: STN-106
  // expect: stone
  int read() const { return r_ ? r_->value : 0; }

 private:
  Resource* r_;
};

// rules: STN-108
// expect: stone: assuming
int read_after_move(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor and move assignment set the owning field to null (STN-108)
  return a.read() + b.read();
}

// rules: STN-108, STN-89
// expect: not-stone: passes 'a.r_', which may be empty, to 'Owner::unchecked'
int unchecked_after_move(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  return a.unchecked() + b.read();
}

// Målet är fullt efter tilldelningen, också när det var flyttat från.
// rules: STN-108
// expect: stone: assuming
int reassign(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  a = Owner{v + 1};
  return a.unchecked() + b.unchecked();
}

// rules: STN-108
// expect: stone: assuming
int assign_from_local(int v) {
  Owner a{v};
  Owner c{v + 1};
  a = std::move(c);
  // analyzer: cplusplus.Move: the move constructor and move assignment set the owning field to null (STN-108)
  return a.unchecked() + c.read();
}

// Ur en referensparameter: anroparen ser tomheten genom sammanfattningen.
// rules: STN-108
// expect: stone: assuming
void steal(Owner& o) { Owner t{std::move(o)}; }

// rules: STN-108
// expect: stone: assuming
int after_steal(int v) {
  Owner a{v};
  steal(a);
  // analyzer: cplusplus.Move: the move constructor and move assignment set the owning field to null (STN-108)
  return a.read();
}

// rules: STN-108, STN-89
// expect: not-stone: passes 'a.r_', which may be empty, to 'Owner::unchecked'
int unchecked_after_steal(int v) {
  Owner a{v};
  steal(a);
  return a.unchecked();
}

// In i std: allt std kan ändra kan vara tomt efteråt.
// rules: STN-108, STN-89
// expect: not-stone: passes 'a.r_', which may be empty, to 'Owner::unchecked'
int unchecked_after_push(int v) {
  Owner a{v};
  std::vector<Owner> w;
  w.push_back(std::move(a));
  return a.unchecked();
}

// rules: STN-108
// expect: stone: assuming
int take(Owner o, int x) { return o.read() + x; }

// I samma uttryck: ordningen är ospecificerad.
// rules: STN-108
// expect: not-stone: 'a' is used in the same expression as std::move(a)
int same_call(int v) {
  Owner a{v};
  return take(std::move(a), a.read());
}

// Självflytt i alla former avvisas.
// rules: STN-108
// expect: not-stone: 'a' is used in the same call as std::move(a)
int self_direct(int v) {
  Owner a{v};
  a = std::move(a);
  return a.read();
}

// rules: STN-108
// expect: stone: assuming
void assign_refs(Owner& x, Owner& y) { x = std::move(y); }

// rules: STN-108
// expect: not-stone: may be the same object and one is changed
int self_via_refs(int v) {
  Owner a{v};
  assign_refs(a, a);
  return a.read();
}

// rules: STN-108
// expect: not-stone: 'a' is used in the same call as std::move(r)
int self_local_ref(int v) {
  Owner a{v};
  Owner& r = a;
  a = std::move(r);
  return a.read();
}

// A second move transfers an empty slot. The guarded read is safe.
// The unguarded variants below must fail at the read.
// rules: STN-108, STN-89
// expect: stone: assuming
int move_twice(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  // analyzer: cplusplus.Move: moving the empty source again leaves 'c' empty, and 'c' is only read through the guarded read() (STN-108)
  Owner c{std::move(a)};
  return b.read() + c.read();
}

// Scalar metadata is copied explicitly.
class Mixed {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Mixed(int v) : r_(new Resource{v}), n_(v) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Mixed() { delete r_; }
  Mixed(const Mixed&) = delete;
  Mixed& operator=(const Mixed&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  Mixed(Mixed&& o) noexcept : r_(std::exchange(o.r_, nullptr)), n_(o.n_) {}
  Mixed& operator=(Mixed&&) = delete;
  // rules: STN-106
  // expect: stone
  int n() const { return n_; }

 private:
  Resource* r_;
  int n_;
};

// rules: STN-108, STN-57
// expect: stone: assuming
int mixed(int v) {
  Mixed a{v};
  Mixed b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor copies the scalar 'n_', so 'a.n()' reads a defined value (STN-57)
  return a.n() + b.n();
}

// The entry state of a moved source follows the owner into the destination.
// An unchecked read still requires the destination to be full.
// rules: STN-141, STN-106, STN-108
// expect: not-stone: loans: passes 'c.r_', which may be empty, to 'Owner::unchecked', which assumes it is not
int twice_unchecked(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  Owner c{std::move(a)};
  return b.unchecked() + c.unchecked();
}

// rules: STN-141, STN-106, STN-108
// expect: not-stone: loans: passes 'c.r_', which may be empty, to 'Owner::unchecked', which assumes it is not
int assign_empty(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  Owner c{v};
  c = std::move(a);
  return b.unchecked() + c.unchecked();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Owner::Owner@15", [] { Owner o{1}; return o.read() == 1 ? 0 : 1; }},
    {"Owner::~Owner", [] { { Owner o{1}; } return 0; }},
    {"Owner::Owner@23", [] { Owner a{1}; Owner b{std::move(a)}; return b.read() == 1 && a.read() == 0 ? 0 : 1; }},
    {"Owner::operator=", [] {
       Owner a{1}, b{2};
       a = std::move(b);
       Owner* self = &a;
       a = std::move(*self);
       return a.read() == 2 && b.read() == 0 ? 0 : 1; }},
    {"Owner::unchecked", [] { Owner o{3}; return o.unchecked() == 3 ? 0 : 1; }},
    {"Owner::read", [] { Owner o{3}; return o.read() == 3 ? 0 : 1; }},
    {"read_after_move", [] { return read_after_move(4) == 4 ? 0 : 1; }},
    {"unchecked_after_move", [] { return unchecked_after_move(4); }},
    {"reassign", [] { return reassign(1) == 3 ? 0 : 1; }},
    {"assign_from_local", [] { return assign_from_local(1) == 2 ? 0 : 1; }},
    {"steal", [] { Owner a{1}; steal(a); return a.read() == 0 ? 0 : 1; }},
    {"after_steal", [] { return after_steal(1) == 0 ? 0 : 1; }},
    {"unchecked_after_steal", [] { return unchecked_after_steal(1); }},
    {"unchecked_after_push", [] { return unchecked_after_push(1); }},
    {"assign_refs", [] { Owner a{1}, b{2}; assign_refs(a, b); return a.read() == 2 ? 0 : 1; }},
    {"take", [] { return take(Owner{1}, 1) == 2 ? 0 : 1; }},
    {"same_call", [] { return same_call(1) == 1 ? 0 : 1; }},
    {"move_twice", [] { return move_twice(1) == 1 ? 0 : 1; }},
    {"Mixed::Mixed@172", [] { Mixed m{1}; return m.n() == 1 ? 0 : 1; }},
    {"Mixed::~Mixed", [] { { Mixed m{1}; } return 0; }},
    {"Mixed::Mixed@180", [] { Mixed a{1}; Mixed b{std::move(a)}; return b.n() == 1 ? 0 : 1; }},
    {"Mixed::n", [] { Mixed m{2}; return m.n() == 2 ? 0 : 1; }},
    {"mixed", [] { return mixed(1) == 2 ? 0 : 1; }},
    {"twice_unchecked", [] { return twice_unchecked(1) == 2 ? 0 : 1; }},
    {"assign_empty", [] { return assign_empty(1) == 2 ? 0 : 1; }})
#endif
