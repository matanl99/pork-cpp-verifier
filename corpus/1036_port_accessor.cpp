// STN-51: a port accessor, a private non-virtual member function that
// returns one element of a port array of *this, is that element at the
// caller. Before `return ports_[i];` (or `.get()`) it may have PORK_PRE,
// assert and local index variables; a const member may return `const I&`.
// Any other function returning such a port is rejected with the forms that
// work.

#include <pork/annotations.hpp>
#include <array>
#include <cassert>
#include <cstddef>
#include <functional>

struct IUnit {
  virtual ~IUnit() = default;
  virtual void poke() = 0;
  virtual void pair(IUnit& other) = 0;
  virtual int peek() const = 0;
};

enum class Slot { first, second };

// rules: STN-51
// expect: stone
inline unsigned bump(unsigned& v) {
  v = 1;
  return 1;
}

class Board {
 public:
  // rules: STN-51
  // expect: stone
  explicit Board(std::array<std::reference_wrapper<IUnit>, 2> u) : units_(u) {}
  // rules: STN-51
  // expect: stone: assuming dispatch IUnit::poke
  void plain(Slot s) { unit(s).poke(); }
  // rules: STN-51
  // expect: stone: assuming dispatch IUnit::poke
  void with_precondition(std::size_t i) { checked_unit(i).poke(); }
  // rules: STN-51
  // expect: stone: assuming dispatch IUnit::poke
  void with_assert(std::size_t i) { asserted_unit(i).poke(); }
  // rules: STN-51
  // expect: stone: assuming dispatch IUnit::peek
  int read(Slot s) const { return const_unit(s).peek(); }
  // rules: STN-51
  // expect: stone: assuming dispatch IUnit::poke
  void with_local(Slot s) { indexed_unit(s).poke(); }
  // Two elements may be the same object, through the accessor too.
  // rules: STN-51
  // expect: not-stone: loans: operands 'units_' and 'units_' of the call to 'IUnit::pair' may be the same object
  void both() { unit(Slot::first).pair(unit(Slot::second)); }
  // rules: STN-51
  // expect: not-stone: loans: operands 'units_' and 'units_' of the call to 'IUnit::pair' may be the same object
  void mixed() { unit(Slot::first).pair(units_[1].get()); }
  // rules: STN-51
  // expect: not-stone: return type IUnit & (a port may not leave a function (STN-51)
  IUnit& exposed(Slot s) { return units_[static_cast<std::size_t>(s)]; }

 private:
  // rules: STN-51
  // expect: stone: assuming
  IUnit& unit(Slot s) { return units_[static_cast<std::size_t>(s)]; }
  // rules: STN-51
  // expect: stone: assuming
  IUnit& checked_unit(std::size_t i) {
    PORK_PRE(i < 2);
    return units_[i].get();
  }
  // rules: STN-51
  // expect: stone: assuming
  IUnit& asserted_unit(std::size_t i) {
    assert(i < 2);
    return units_[i];
  }
  // rules: STN-51
  // expect: stone: assuming
  const IUnit& const_unit(Slot s) const { return units_[static_cast<std::size_t>(s)]; }
  // rules: STN-51
  // expect: stone: assuming
  IUnit& indexed_unit(Slot s) {
    const std::size_t i = static_cast<std::size_t>(s);
    return units_[i];
  }
  // .at is no use of a port array.
  // rules: STN-51
  // expect: not-stone: return type IUnit & (a port may not leave a function (STN-51)
  IUnit& at_unit(std::size_t i) { return units_.at(i); }
  // rules: STN-51
  // expect: not-stone: return type IUnit & (a port may not leave a function (STN-51)
  virtual IUnit& dispatched(Slot s) { return units_[static_cast<std::size_t>(s)]; }
  // rules: STN-51
  // expect: not-stone: return type IUnit & (a port may not leave a function (STN-51)
  IUnit& counting(Slot s) {
    ++calls_;
    return units_[static_cast<std::size_t>(s)];
  }
  // An index whose initializer writes (a call, an assignment) is no index:
  // a call of the accessor would hide the write.
  // rules: STN-51
  // expect: not-stone: return type IUnit & (a port may not leave a function (STN-51)
  IUnit& bumped(unsigned& v) {
    const unsigned i = bump(v);
    return units_[i];
  }
  // rules: STN-51
  // expect: not-stone: return type IUnit & (a port may not leave a function (STN-51)
  IUnit& assigned(unsigned& v) {
    const unsigned i = (v = 0);
    return units_[i];
  }
  std::array<std::reference_wrapper<IUnit>, 2> units_;
  int calls_ = 0;
};
