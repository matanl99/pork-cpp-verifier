// STN-51: a port array, `std::array<std::reference_wrapper<I>, N>` with I an
// interface, is N port references chosen by index. It is set from a
// constructor parameter and used only as `ports_[i].get()` (or converted to
// I&). Every case gets the same verdict as with N single port reference
// fields: an element may be any I, also *this when the class is one.
#include <array>
#include <cstddef>
#include <functional>

struct IPort {
  // rules: STN-51
  // expect: stone
  virtual ~IPort() = default;
  virtual void poke() = 0;
  virtual void pair(IPort& other) = 0;
  virtual void take(int& x) = 0;
};

class Ports : public IPort {
 public:
  // rules: STN-51
  // expect: stone
  explicit Ports(std::array<std::reference_wrapper<IPort>, 2> s) : s_(s) {}
  // rules: STN-51
  // expect: stone
  void poke() override { ++n_; }
  // rules: STN-51, STN-52
  // expect: stone: assuming dispatch IPort::poke
  void pair(IPort& o) override { o.poke(); }
  // rules: STN-51
  // expect: stone
  void take(int& x) override { ++x; }

  // rules: STN-51, STN-52
  // expect: stone: assuming dispatch IPort::poke, std::array::operator[], std::reference_wrapper::get
  void poke_one(std::size_t i) { s_[i].get().poke(); }
  // An element as a non-const reference argument: its target is no variable
  // or field (STN-26), as for any reference returned by a call.
  // rules: STN-51, STN-26
  // expect: not-stone: argument for a non-const reference must be a variable or a field
  void hand_over(std::size_t i) { poke_through(s_[i]); }
  // rules: STN-51, STN-52
  // expect: stone: assuming dispatch IPort::poke
  static void poke_through(IPort& p) { p.poke(); }
  // rules: STN-51, STN-52
  // expect: stone: assuming
  void poke_in_const() const { s_[0].get().poke(); }
  // A loan of a field across a call through an element, as with a port field.
  // rules: STN-51, STN-52
  // expect: stone: assuming
  void loan_across() {
    int& r = n_;
    s_[0].get().poke();
    ++r;
  }

  // Two elements may be the same object.
  // rules: STN-51
  // expect: not-stone: loans: operands 's_' and 's_' of the call to 'IPort::pair' may be the same object
  void two() { s_[0].get().pair(s_[1].get()); }
  // An element may be *this.
  // rules: STN-51
  // expect: not-stone: loans: operands 's_' and '*this' of the call to 'IPort::pair' may be the same object
  void with_self() { s_[0].get().pair(*this); }
  // rules: STN-51
  // expect: not-stone: loans: operands 's_' and '*this.n_' of the call to 'IPort::take' may be the same object
  void field_arg() { s_[0].get().take(n_); }
  // Rebinding an element is no allowed use of the array.
  // rules: STN-51
  // expect: not-stone: expression of type std::array<std::reference_wrapper<IPort>, 2>
  void rebind(IPort& other) { s_[0] = other; }
  // i is a value parameter that nothing borrows: poke cannot see it.
  // rules: STN-51, STN-20
  // expect: stone: assuming dispatch IPort::poke
  void index_effect(std::size_t i) { s_[i++].get().poke(); }

 private:
  std::array<std::reference_wrapper<IPort>, 2> s_;
  int n_ = 0;
};

// Set from anything but a parameter of its type: rejected.
class FromElements : public IPort {
 public:
  // rules: STN-51
  // expect: not-stone: port array 's_' must be copied from a parameter of its type
  FromElements(IPort& a, IPort& b) : s_{a, b} {}
  // rules: STN-51
  // expect: stone
  void poke() override {}
  // rules: STN-51
  // expect: stone
  void pair(IPort&) override {}
  // rules: STN-51
  // expect: stone
  void take(int&) override {}

 private:
  std::array<std::reference_wrapper<IPort>, 2> s_;
};

// An interface with a field is no interface: no port array either, and the
// reason names the field that keeps it from being one.
struct IWithName {
  // rules: STN-51
  // expect: stone
  virtual ~IWithName() = default;
  virtual void poke() = 0;
  int id = 0;
};
class NotPorts {
 public:
  // rules: STN-51
  // expect: not-stone: field 's_' of NotPorts has type std::array<std::reference_wrapper<IWithName>, 2> (no port array: IWithName is no interface: it has field 'id' (STN-51))
  explicit NotPorts(std::array<std::reference_wrapper<IWithName>, 2> s) : s_(s) {}

 private:
  std::array<std::reference_wrapper<IWithName>, 2> s_;
};
// The same for a single reference field, and for a field in a base.
class NotPort {
 public:
  // rules: STN-51
  // expect: not-stone: field 'p_' of NotPort has type IWithName & (no port reference: IWithName is no interface: it has field 'id' (STN-51))
  explicit NotPort(IWithName& p) : p_(p) {}

 private:
  IWithName& p_;
};
struct IDerived : IWithName {
  virtual void more() = 0;
};
class NotPortsByBase {
 public:
  // rules: STN-51
  // expect: not-stone: (no port array: IDerived is no interface: its base IWithName is no interface: it has field 'id' (STN-51))
  explicit NotPortsByBase(std::array<std::reference_wrapper<IDerived>, 2> s) : s_(s) {}

 private:
  std::array<std::reference_wrapper<IDerived>, 2> s_;
};

// A base that is not polymorphic is no interface, with or without fields.
struct Marker {};
struct IMarked : Marker {
  virtual ~IMarked() = default;
  virtual void poke() = 0;
};
class NotPortByMarker {
 public:
  // rules: STN-51
  // expect: not-stone: (no port reference: IMarked is no interface: its base Marker has no virtual function (STN-51))
  explicit NotPortByMarker(IMarked& p) : p_(p) {}

 private:
  IMarked& p_;
};

#ifdef PORK_RUN
#include <pork/run.hpp>
struct Count : IPort {
  int n = 0;
  void poke() override { ++n; }
  void pair(IPort& o) override { o.poke(); }
  void take(int& x) override { ++x; }
};
PORK_RUN_CASES(
    {"Ports::poke_one", [] {
       Count a, b;
       Ports p({a, b});
       p.poke_one(1);
       p.poke_one(0);
       p.poke_in_const();
       p.loan_across();
       return a.n == 3 && b.n == 1 ? 0 : 1;
     }})
#endif
