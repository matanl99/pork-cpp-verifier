// STN-179: a method of a class that only bad fields keep from being an object
// type is checked as if they were not there, when it does not touch them and
// writes nothing in *this.

#include <atomic>
#include <cstddef>
#include <mutex>
#include <thread>
#include <tuple>
#include <variant>
#include <vector>

// A getter that does not touch the pointer field.
class Named {
 public:
  // rules: STN-179
  // expect: stone
  int number() const { return n_; }
  // rules: STN-179
  // expect: not-stone: member of non-object type Named (field 'up_' of Named has type Named * (Named reaches Named: a link in a graph, not a loan, STN-172))
  const Named* up() const { return up_; }

 private:
  int n_ = 0;
  Named* up_ = nullptr;
};

// Without const, but writes nothing.
class Getter {
 public:
  // rules: STN-179
  // expect: stone
  int number() { return n_; }

 private:
  int n_ = 0;
  Getter* up_ = nullptr;
};

// Hands out a non-const reference into *this: that is writing.
class Leak {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type Leak
  int& at() { return n_; }

 private:
  int n_ = 0;
  Leak* up_ = nullptr;
};

// A tagged union: reading the tag is accepted, writing it is not (the union's
// users rely on it), nor is touching the union.
class Tagged {
 public:
  // rules: STN-179
  // expect: stone
  int kind() const { return kind_; }
  // rules: STN-179
  // expect: not-stone: member of non-object type Tagged
  void set_kind(int k) { kind_ = k; }
  // rules: STN-179
  // expect: not-stone: member of non-object type Tagged
  int as_int() const { return kind_ == 0 ? u_.i : 0; }

 private:
  int kind_ = 0;
  union {
    int i;
    double d;
  } u_{};
};

// The whole object counts as every field.
class Whole {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type Whole
  void reset() { *this = Whole(); }
  // rules: STN-179
  // expect: stone
  int value() const { return v_; }

 private:
  int v_ = 0;
  Whole* self_ = nullptr;
};

// Touching the field through a member pointer, a lambda or a macro.
#define PFU_FIELD u_.i
class Hidden {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type Hidden
  int by_member_pointer() const {
    auto p = &Hidden::u_;
    return (this->*p).i;
  }
  // rules: STN-179
  // expect: not-stone: member of non-object type Hidden
  int by_lambda() const {
    return [this] { return u_.i; }();
  }
  // rules: STN-179
  // expect: not-stone: member of non-object type Hidden
  int by_macro() const { return PFU_FIELD; }
  // rules: STN-179
  // expect: stone
  int plain() const { return n_; }

 private:
  union U {
    int i;
    float f;
  } u_{};
  int n_ = 0;
};

// A call to a method that touches the field stops at the call.
class Via {
 public:
  // rules: STN-179
  // expect: not-stone: calls non-stone 'Via::helper'
  int get() const { return helper(); }

 private:
  // rules: STN-179
  // expect: not-stone: member of non-object type Via
  int helper() const { return up_ != nullptr ? 1 : 0; }
  Via* up_ = nullptr;
};

// Two bad fields: touching either one is touching a bad field.
class Two {
 public:
  // rules: STN-179
  // expect: stone
  int count() const { return n_; }
  // rules: STN-179
  // expect: not-stone: member of non-object type Two (field 'a_' of Two has type Two * (Two reaches Two: a link in a graph, not a loan, STN-172))
  bool has_second() const { return b_ != nullptr; }

 private:
  Two* a_ = nullptr;
  int n_ = 0;
  Two* b_ = nullptr;
};

// A bad field in a base: the base's fields follow the same rule.
class Base {
 protected:
  Base* link_ = nullptr;
  int depth_ = 0;
};
class Derived : public Base {
 public:
  // rules: STN-179
  // expect: stone
  int depth() const { return depth_ + extra_; }
  // rules: STN-179
  // expect: not-stone: member of non-object type Derived (Derived has base Base (field 'link_' of Base
  bool linked() const { return link_ != nullptr; }

 private:
  int extra_ = 0;
};

// A lock type: nothing is accepted, not even reading.
class Shared {
 public:
  // A mutex with private fields is a self-locking class (STN-238): the
  // function shall take the lock first.
  // rules: STN-179, STN-238
  // expect: not-stone: member function of the self-locking class Shared does not take its lock first
  std::size_t size() const { return n_; }

 private:
  std::mutex m_;
  std::size_t n_ = 0;
};

// std::atomic deeper in a field, in a class with a bad field.
struct Counter {
  std::atomic<int> hits{0};
};
class Deep {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type Deep
  int value() const { return v_; }

 private:
  Counter c_;
  int v_ = 0;
  Deep* up_ = nullptr;
};

// A lock or thread type as an element of std::tuple or std::variant (a
// template parameter pack), in a class with a bad field.
class SharedInTuple {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type SharedInTuple
  std::size_t size() const { return n_; }

 private:
  std::tuple<std::mutex, int> m_;
  std::size_t n_ = 0;
};
class ThreadInTuple {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type ThreadInTuple
  int value() const { return v_; }

 private:
  std::tuple<std::thread> t_;
  int v_ = 0;
  ThreadInTuple* up_ = nullptr;
};
class AtomicInVariant {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type AtomicInVariant
  int value() const { return v_; }

 private:
  std::variant<int, std::atomic<int>> a_;
  int v_ = 0;
  AtomicInVariant* up_ = nullptr;
};

class PointerInTuple {
 public:
  // rules: STN-179
  // expect: not-stone: member of non-object type PointerInTuple
  long value() const { return v_; }

 private:
  std::tuple<int, std::mutex*> m_;
  long v_ = 0;
};

// Callers still see the bad field (STN-179 is about the method only).
// rules: STN-179
// expect: not-stone: parameter 'n' has type const Named & (field 'up_' of Named has type Named * (Named reaches Named: a link in a graph, not a loan, STN-172))
int by_ref(const Named& n) { return n.number(); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"Named::number", [] { return Named().number(); }},
    {"Getter::number", [] {
       Getter g;
       return g.number();
     }},
    {"Tagged::kind", [] { return Tagged().kind(); }},
    {"Whole::value", [] { return Whole().value(); }},
    {"Hidden::plain", [] { return Hidden().plain(); }},
    {"Two::count", [] { return Two().count(); }},
    {"Derived::depth", [] { return Derived().depth(); }})
#endif
