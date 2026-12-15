#include "shapes.hpp"

// Safe: get() reaches Fixed::get, defined, through read in lib.cpp.
// rules: STN-115
// expect: stone: assuming dispatch
Fixed::Fixed() : cached(0) { cached = read(*this); }

// rules: STN-115
// expect: stone: assuming dispatch
Fixed::~Fixed() { (void)forward(*this); }

// Safe: the final overrider is in lib.cpp, and does not call back.
// rules: STN-115
// expect: stone: assuming dispatch
Counted::Counted() : cached(0) { cached = read_twice(*this); }

// get() is defined but calls base(), pure in Layered.
// rules: STN-115
// expect: not-stone: calls pure virtual 'Layered::base' on the object under construction or destruction (through 'read')
Layered::Layered() : cached(0) { cached = read(*this); }

// Two units away: forward (chain.cpp) -> read (lib.cpp) -> Port::get.
// rules: STN-115
// expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction (through 'forward')
Pure::Pure() : cached(0) { cached = forward(*this); }

// The same in the destructor.
// rules: STN-115
// expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction (through 'read_twice')
Pure::~Pure() { (void)read_twice(*this); }

// Through a member function defined in lib.cpp.
// rules: STN-115
// expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction (through 'Member::helper')
Member::Member() : cached(0) { cached = helper(); }

// Safe paths, also through a cycle in lib.cpp.
struct Quiet : Port {
  unsigned cached;
  // rules: STN-115
  // expect: stone
  Quiet() : cached(0) {
    const unsigned a = safe_forward(*this);
    const unsigned b = ping(*this, 3);
    cached = a + b;
  }
};

// No body anywhere.
struct Lost : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: passes the object under construction or destruction to 'nowhere', whose body pork does not analyse
  Lost() : cached(0) { cached = nowhere(*this); }
};

// The callee hands the object to a dispatching call.
struct Told : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: passes the object under construction or destruction to 'tell', which hands it to the dispatching call 'Observer::notify'
  explicit Told(Observer& o) : cached(0) { cached = tell(*this, o); }
};
