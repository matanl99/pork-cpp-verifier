// Explicita destruktoranrop (STN-107): objektet förstörs igen där det går ur
// scope, så o.~T() ger en andra körning av destruktorn (dubbel frigöring för
// en klass som äger något).
#include <memory>
#include <utility>

struct Resource {
  int value;
};

struct Counter {
  int n;
  // rules: STN-68
  // expect: stone
  ~Counter() { n = 0; }
};

// rules: STN-107
// expect: not-stone: explicit destructor call
void end_counter(Counter& c) { c.~Counter(); }

// rules: STN-107
// expect: not-stone: explicit destructor call
void end_through_this(Counter& c) { (&c)->~Counter(); }

struct Holder {
  std::unique_ptr<Resource> p;
  // rules: STN-68
  // expect: stone: assuming
  ~Holder() { p.reset(); }
};

// rules: STN-107
// expect: not-stone: explicit destructor call
void end_holder(Holder& h) { h.~Holder(); }

class Owner {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Owner(int v) : r_(new Resource{v}) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Owner() { delete r_; }
  Owner(Owner&&) = delete;
  // rules: STN-107
  // expect: not-stone: explicit destructor call
  void end() { this->~Owner(); }

 private:
  Resource* r_;
};

// rules: STN-107
// expect: not-stone: explicit destructor call
void end_owner(Owner& o) { o.~Owner(); }

// rules: STN-107
// expect: not-stone: calls non-stone 'end_owner'
int twice(int v) {
  Owner o{v};
  end_owner(o);
  return 0;
}

// Pseudodestruktor för en skalär: ett indirekt anrop (STN-23).
using Int = int;
// rules: STN-107, STN-23
// expect: not-stone: indirect call
void end_int(Int& x) { x.~Int(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Counter::~Counter", [] { { Counter c{1}; } return 0; }},
    {"Holder::~Holder", [] { { Holder h{std::make_unique<Resource>(Resource{1})}; } return 0; }},
    {"Owner::Owner", [] { Owner o{1}; return 0; }},
    {"Owner::~Owner", [] { { Owner o{1}; } return 0; }},
    {"twice", [] { return twice(1); }})
#endif
