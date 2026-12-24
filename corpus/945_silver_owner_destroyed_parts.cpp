// pork-args: --silver
//
// Owners (SLV-75) destroyed as parts: a parameter by value, destroyed by
// the called function, and fields of a local aggregate, destroyed field by
// field in reverse order (SLV-74).

#include <pork/annotations.hpp>
#include <utility>

class Owner {
 public:
  // rules: SLV-75
  // expect: silver: assuming operator delete, operator new
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: SLV-74, SLV-75
  // expect: silver: assuming operator delete
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: SLV-75
  // expect: silver: assuming std::exchange
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: SLV-75
  // expect: silver
  bool has_value() const { return p_ != nullptr; }
  // rules: SLV-75
  // expect: silver: requires non-empty 'this->p_'
  int value() const {
    PORK_PRE(p_ != nullptr);
    return *p_;
  }
  // rules: SLV-74
  // expect: silver: assuming operator delete
  static int take(Owner a) { return a.has_value() ? a.value() : -1; }

 private:
  int* p_;
};

struct Holder {
  Owner owner;
};

struct Pair {
  int k;
  Owner first;
  Owner second;
};

struct Outer {
  Holder holder;
  int z;
};

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange
int taken(int x) {
  PORK_POST(int r, r == x);
  Owner a(x);
  return Owner::take(std::move(a));
}

// rules: SLV-74
// expect: stone: not silver: postcondition of 'taken_wrong'
int taken_wrong(int x) {
  PORK_POST(int r, r == 0);
  Owner a(x);
  return Owner::take(std::move(a));
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange
int taken_source_empty(int x) {
  PORK_POST(int r, r == 0);
  Owner a(x);
  int t = Owner::take(std::move(a));
  (void)t;
  // analyzer: cplusplus.Move: the move constructor clears p_ and has_value only tests it for null
  return a.has_value() ? 1 : 0;
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new
int taken_prvalue(int x) {
  PORK_POST(int r, r == x);
  return Owner::take(Owner(x));
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new, std::exchange
int held(int x) {
  PORK_POST(int r, r == x);
  Owner a(x);
  Holder h{std::move(a)};
  return h.owner.value();
}

// rules: SLV-74
// expect: stone: not silver: postcondition of 'held_wrong'
int held_wrong(int x) {
  PORK_POST(int r, r == 0);
  Owner a(x);
  Holder h{std::move(a)};
  return h.owner.value();
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new
int paired(int x, int y) {
  PORK_PRE(x > -1000 && x < 1000 && y > -1000 && y < 1000);
  PORK_POST(int r, r == x - y);
  Pair p{1, Owner(x), Owner(y)};
  return p.first.value() - p.second.value();
}

// rules: SLV-74
// expect: silver: assuming operator delete, operator new
int nested(int x) {
  PORK_POST(int r, r == x);
  Outer o{Holder{Owner(x)}, 3};
  return o.holder.owner.value();
}
