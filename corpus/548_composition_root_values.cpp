// STN-188: a composition root whose constructor also takes a value (a
// name, a path) besides its ports. Where the class holds only ports and
// values that keep no borrow, a `const T&` of such a value is copied or
// read, never kept, and its argument may be a literal or a temporary.
// std-trust: builtin
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct Screen {
  // rules: STN-188
  // expect: stone
  virtual ~Screen() = default;
  virtual void draw(int x) = 0;
};
struct Term final : Screen {
  int last = 0;
  // rules: STN-188
  // expect: stone
  void draw(int x) override { last = x; }
};

class Named final {
 public:
  // rules: STN-188
  // expect: stone: assuming
  Named(const std::string& name, Screen& s) : name_(name), s_(s) {}
  // rules: STN-188
  // expect: stone: assuming
  virtual ~Named() = default;
  // rules: STN-188
  // expect: stone: assuming
  int show() {
    s_.draw(static_cast<int>(name_.size()));
    return 1;
  }

 private:
  std::string name_;
  Screen& s_;
};
class ByValue final {
 public:
  // rules: STN-188
  // expect: stone: assuming
  ByValue(std::string name, Screen& s) : name_(std::move(name)), s_(s) {}
  // rules: STN-188
  // expect: stone: assuming
  virtual ~ByValue() = default;
  // rules: STN-188
  // expect: stone: assuming
  int show() {
    s_.draw(static_cast<int>(name_.size()));
    return 1;
  }

 private:
  std::string name_;
  Screen& s_;
};
// The name goes to a base that copies it.
struct NamedState {
  // rules: STN-188
  // expect: stone: assuming
  explicit NamedState(const std::string& n) : name_(n) {}
  // rules: STN-188
  // expect: stone: assuming
  virtual ~NamedState() = default;
  std::string name_;
};
class Idle final : public NamedState {
 public:
  // rules: STN-188
  // expect: stone: assuming
  Idle(const std::string& name, Screen& s) : NamedState(name), s_(s) {}
  // rules: STN-188
  // expect: stone: assuming
  int show() {
    s_.draw(static_cast<int>(name_.size()));
    return 1;
  }

 private:
  Screen& s_;
};

// rules: STN-188
// expect: stone: assuming
int literal_name() {
  Term t;
  Named n("Idle", t);
  return n.show();
}
// The local is copied: it may change while the root lives.
// rules: STN-188
// expect: stone: assuming
int local_name() {
  Term t;
  std::string nm = "Idle";
  Named n(nm, t);
  nm = "x";
  return n.show();
}
// rules: STN-188
// expect: stone: assuming
int value_name() {
  Term t;
  ByValue n("Idle", t);
  return n.show();
}
// rules: STN-188
// expect: stone: assuming
int base_name() {
  Term t;
  Idle idle("Idle", t);
  return idle.show();
}
// The port is still lent.
// rules: STN-188
// expect: not-stone: uses 't' while the composition root 'n' borrows it (STN-188)
int port_used() {
  Term t;
  Named n("Idle", t);
  t.draw(1);
  return n.show();
}

// A class that may keep a borrow of the value: as before.
class Viewed final {
 public:
  // rules: STN-188
  // expect: stone: assuming
  Viewed(const std::string& name, Screen& s) : name_(name), s_(s) {}
  // rules: STN-188
  // expect: stone: assuming
  virtual ~Viewed() = default;
  // rules: STN-188
  // expect: stone: assuming
  int show() {
    s_.draw(static_cast<int>(name_.size()));
    return 1;
  }

 private:
  std::string_view name_;
  Screen& s_;
};
class Referred final {
 public:
  // rules: STN-188
  // expect: stone: assuming
  Referred(const std::string& name, Screen& s) : name_(name), s_(s) {}
  // rules: STN-188
  // expect: stone: assuming
  virtual ~Referred() = default;
  // rules: STN-188
  // expect: stone: assuming
  int show() {
    s_.draw(static_cast<int>(name_.size()));
    return 1;
  }

 private:
  const std::string& name_;
  Screen& s_;
};
struct ViewBase {
  // rules: STN-188
  // expect: stone: assuming
  explicit ViewBase(const std::string& n) : name_(n) {}
  // rules: STN-188
  // expect: stone: assuming
  virtual ~ViewBase() = default;
  std::string_view name_;
};
class ViewedThroughBase final : public ViewBase {
 public:
  // rules: STN-188
  // expect: stone: assuming
  ViewedThroughBase(const std::string& name, Screen& s) : ViewBase(name), s_(s) {}
  // rules: STN-188
  // expect: stone: assuming
  int show() {
    s_.draw(static_cast<int>(name_.size()));
    return 1;
  }

 private:
  Screen& s_;
};
// rules: STN-188
// expect: not-stone: local variable 'n' is no composition root: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one (STN-188)
int viewed() {
  Term t;
  Viewed n("Idle", t);
  return n.show();
}
// rules: STN-188
// expect: not-stone: local variable 'n' is no composition root: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one (STN-188)
int referred() {
  Term t;
  Referred n("Idle", t);
  return n.show();
}
// rules: STN-188
// expect: not-stone: local variable 'n' is no composition root: each reference argument of its constructor shall name a local declared alone before it in its block or an enclosing one (STN-188)
int viewed_through_base() {
  Term t;
  ViewedThroughBase n("Idle", t);
  return n.show();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"literal_name", [] { return literal_name() == 1 ? 0 : 1; }},
               {"local_name", [] { return local_name() == 1 ? 0 : 1; }},
               {"value_name", [] { return value_name() == 1 ? 0 : 1; }},
               {"base_name", [] { return base_name() == 1 ? 0 : 1; }})
#endif
