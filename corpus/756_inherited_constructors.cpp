// STN-217: a constructor inherited with `using Base::Base;` is the base's
// constructor with the same arguments, then the derived class's own fields.
// std-trust: builtin

#include <string>

struct Account {
  int balance;
  // rules: STN-217
  // expect: stone
  explicit Account(int start) : balance(start > 1000000 || start < 0 ? 0 : start) {}
};

struct Savings : Account {
  // rules: STN-217
  // expect: stone
  using Account::Account;
};

// rules: STN-217
// expect: stone
int opened() {
  Savings s(40);
  return s.balance;
}

struct Fees : Account {
  // rules: STN-217
  // expect: stone
  using Account::Account;
  int fee = 5;
};

// rules: STN-217
// expect: stone
int after_fee() {
  Fees f(40);
  return f.balance - f.fee;
}

struct Label {
  std::string text;
  // rules: STN-217
  // expect: stone: assuming
  explicit Label(const std::string& t) : text(t) {}
};

struct Title : Label {
  // rules: STN-217
  // expect: stone: assuming
  using Label::Label;
};

// rules: STN-217
// expect: stone: assuming
std::size_t title_length() {
  Title t("Report");
  return t.text.size();
}

// A field without an initializer stays uninitialized.
struct Raw : Account {
  // rules: STN-217
  // expect: not-stone: field 'extra' of Raw is not initialized by the constructor
  using Account::Account;
  int extra;
};

// rules: STN-217, STN-66
// expect: not-stone: calls non-stone 'Raw::Raw (inherited from Account::Account)'
int raw() {
  Raw r(1);
  return r.balance;
}

struct Drain {
  int taken;
  // rules: STN-217
  // expect: stone
  explicit Drain(int& from) : taken(from) { from = 0; }
};

struct Pump : Drain {
  // rules: STN-217
  // expect: not-stone: constructor inherited from Drain with parameter 'from' of type int &: only values, by value or const& (STN-217)
  using Drain::Drain;
};

// The argument passes through unseen: a T& parameter is not followed.
// rules: STN-217
// expect: not-stone: calls non-stone 'Pump::Pump (inherited from Drain::Drain)'
int pumped() {
  int water = 3;
  Pump p(water);
  return p.taken + water;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"opened", [] { return opened() == 40 ? 0 : 1; }},
               {"after_fee", [] { return after_fee() == 35 ? 0 : 1; }},
               {"title_length", [] { return title_length() == 6 ? 0 : 1; }})
#endif
