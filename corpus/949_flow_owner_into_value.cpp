// BRZ-3: an owner (STN-106) moved into a parameter by value passes its
// value to the call; the flow follows it.

#include <pork/annotations.hpp>
#include <utility>

class Owner {
 public:
  // rules: STN-106
  // expect: stone: assuming
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: STN-106
  // expect: stone: assuming
  ~Owner() { delete p_; }
  Owner(const Owner&) = delete;
  Owner& operator=(const Owner&) = delete;
  // rules: STN-106
  // expect: stone: assuming
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  // rules: STN-106
  // expect: stone
  int value_or(int d) const { return p_ != nullptr ? *p_ : d; }
  // rules: STN-106
  // expect: stone: assuming operator delete
  static int consume(Owner o) { return o.value_or(0); }

 private:
  int* p_;
};

// rules: BRZ-3
// expect: bronze: assuming
int consumed(int x) {
  PORK_DEPENDS_RESULT(x);
  Owner a(x);
  return Owner::consume(std::move(a));
}

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
int consumed_undeclared(int x, int y) {
  PORK_DEPENDS_RESULT(y);
  Owner a(x);
  return Owner::consume(std::move(a)) + y;
}

// The owner is empty only when the move ran: what is read after it depends
// on the condition.
// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on take, which PORK_DEPENDS does not allow
// expect-violation
int moved_if_read(int x, bool take) {
  PORK_DEPENDS_RESULT(x);
  Owner a(x);
  if (take) {
    int y = Owner::consume(std::move(a));
    (void)y;
  }
  // analyzer: cplusplus.Move: the move constructor clears p_, and value_or and consume only test it for null
  return a.value_or(0);
}

// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on take, which PORK_DEPENDS does not allow
// expect-violation
int moved_if_moved_again(int x, bool take) {
  PORK_DEPENDS_RESULT(x);
  Owner a(x);
  if (take) {
    int y = Owner::consume(std::move(a));
    (void)y;
  }
  // analyzer: cplusplus.Move: the move constructor clears p_, and value_or and consume only test it for null
  return Owner::consume(std::move(a));
}

// rules: BRZ-3
// expect: bronze: assuming
int moved_if_declared(int x, bool take) {
  PORK_DEPENDS_RESULT(x, take);
  Owner a(x);
  if (take) {
    int y = Owner::consume(std::move(a));
    (void)y;
  }
  // analyzer: cplusplus.Move: the move constructor clears p_, and value_or and consume only test it for null
  return a.value_or(0);
}

// The initializer is evaluated once: the call gets a's value, not the
// emptied a.
// rules: BRZ-3, BRZ-6
// expect: stone: not bronze: the result depends on x, which PORK_DEPENDS does not allow
// expect-violation
int moved_into_local(int x) {
  PORK_DEPENDS_RESULT();
  Owner a(x);
  int y = Owner::consume(std::move(a));
  return y;
}

// Under ?:, && or || the move may not run: no flow (the owner is empty or
// not depending on the condition).
// rules: BRZ-3
// expect: stone: not bronze: flow not computed: owner moved into a parameter by value inside &&, || or ?:
// expect-violation
int moved_in_branch(int x, bool take) {
  PORK_DEPENDS_RESULT();
  Owner a(x);
  int y = take ? Owner::consume(std::move(a)) : 0;
  (void)y;
  // analyzer: cplusplus.Move: the move constructor clears p_, and value_or and consume only test it for null
  return a.value_or(0);
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: owner moved into a parameter by value inside &&, || or ?:
// expect-violation
int moved_after_and(int x, bool take) {
  PORK_DEPENDS_RESULT();
  Owner a(x);
  bool y = take && Owner::consume(std::move(a)) != 0;
  (void)y;
  // analyzer: cplusplus.Move: the move constructor clears p_, and value_or and consume only test it for null
  return a.value_or(0);
}

// rules: BRZ-3
// expect: stone: not bronze: flow not computed: owner moved into a parameter by value inside &&, || or ?:
// expect-violation
int moved_after_or(int x, bool take) {
  PORK_DEPENDS_RESULT();
  Owner a(x);
  bool y = take || Owner::consume(std::move(a)) != 0;
  (void)y;
  // analyzer: cplusplus.Move: the move constructor clears p_, and value_or and consume only test it for null
  return a.value_or(0);
}
