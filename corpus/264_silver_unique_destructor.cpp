// SLV-77: en std::unique_ptr<T> eller ett ägande fält till T med egen
// destruktor: förstörelsen anropar den om objektet finns. En lokal
// unique_ptr förstörs vid blockets slut (SLV-74), reset() och `= nullptr`
// förstör det gamla objektet, `p = std::move(q)` tar det nya värdet och
// förstör sedan det gamla, och `delete f` förstör det fältet äger.
// std::make_unique<T>(args...) kör T:s egen konstruktor med argumenten.
// T vars fält eller baser kör egna destruktorer översätts inte än.
// pork-args: --silver
#include <cassert>
#include <memory>
#include <utility>
#include <pork/annotations.hpp>

// Destruktorn kontrollerar att objektet bara förstörs en gång.
struct Once {
  int alive = 1;
  // rules: SLV-77
  // expect: silver
  Once() {}
  // rules: SLV-77
  // expect: silver
  ~Once() {
    assert(alive == 1);
    alive = 0;
  }
};

// reset() förstör, och blockets slut förstör inte igen (p är tom).
// rules: SLV-77
// expect: silver: assuming
void reset_once() {
  auto p = std::make_unique<Once>();
  p.reset();
}

// rules: SLV-77
// expect: silver: assuming
void null_assign_once() {
  auto p = std::make_unique<Once>();
  p = nullptr;
}

// Flytten tömmer q: det flyttade objektet förstörs bara av p.
// rules: SLV-77
// expect: silver: assuming
void moved_once() {
  auto q = std::make_unique<Once>();
  auto p = std::move(q);
}

struct Div {
  int d;
  int q = 0;
  // rules: SLV-77
  // expect: silver
  explicit Div(int x) : d(x) {}
  // rules: SLV-77
  // expect: stone: not silver: division by zero
  ~Div() { q = 100 / d; }
};

// rules: SLV-77
// expect: silver: assuming
int div_ok(int x) {
  PORK_PRE(x != 0);
  auto p = std::make_unique<Div>(x);
  return p->d;
}

// rules: SLV-77
// expect: stone: not silver: division by zero
int div_zero(int x) {
  auto p = std::make_unique<Div>(x);
  return 1;
}

// Bara reset() kan förstöra objektet med d == x: det nya har d == 1.
// rules: SLV-77
// expect: stone: not silver: division by zero
int reset_destroys(int x) {
  auto p = std::make_unique<Div>(1);
  p->d = x;
  p.reset();
  p = std::make_unique<Div>(1);
  return 1;
}

// Bara tilldelningen kan förstöra det gamla objektet med d == x.
// rules: SLV-77
// expect: stone: not silver: division by zero
int assign_destroys_old(int x) {
  auto p = std::make_unique<Div>(1);
  p->d = x;
  p = std::make_unique<Div>(1);
  return 1;
}

// Det gamla förstörs efter att det nya värdet tagits ([unique.ptr.single.asgn]):
// här spelar ordningen ingen roll för resultatet, men båda förstörs.
// rules: SLV-77
// expect: silver: assuming
int assign_ok(int x) {
  PORK_PRE(x != 0);
  auto p = std::make_unique<Div>(x);
  p = std::make_unique<Div>(x);
  return p->d;
}

class Holder {
 public:
  // rules: SLV-77
  // expect: silver: assuming
  explicit Holder(int x) : t_(new Div(x)) {}
  // Ett godtyckligt objekt kan ha d == 0.
  // rules: SLV-77
  // expect: stone: not silver: division by zero
  ~Holder() { delete t_; }
  Holder(Holder&&) = delete;

 private:
  Div* t_;
};

// delete t_ förstör Div med d == x.
// rules: SLV-77
// expect: stone: not silver: division by zero
int owning_field(int x) {
  Holder h{x};
  return 1;
}

// rules: SLV-77
// expect: silver: assuming
int owning_field_ok(int x) {
  PORK_PRE(x != 0);
  Holder h{x};
  return 1;
}

// --- Översätts inte än ------------------------------------------------------------

struct Outer {
  Div inner;
};

// rules: SLV-77
// expect: stone: not silver: cannot translate to C: std::unique_ptr to struct Outer, whose members or bases run user-provided destructors
bool owns_outer(const std::unique_ptr<Outer>& p) { return p != nullptr; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"reset_once", [] { reset_once(); return 0; }},
    {"null_assign_once", [] { null_assign_once(); return 0; }},
    {"moved_once", [] { moved_once(); return 0; }},
    {"div_ok", [] { return div_ok(5) == 5 ? 0 : 1; }},
    {"div_zero", [] { return div_zero(0); }},
    {"reset_destroys", [] { return reset_destroys(0); }},
    {"assign_destroys_old", [] { return assign_destroys_old(0); }},
    {"assign_ok", [] { return assign_ok(3) == 3 ? 0 : 1; }},
    {"owning_field", [] { return owning_field(0); }},
    {"owning_field_ok", [] { return owning_field_ok(2) == 1 ? 0 : 1; }})
#endif
