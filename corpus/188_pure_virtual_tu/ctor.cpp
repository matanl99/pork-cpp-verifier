// STN-115 across translation units: the object under construction goes to
// a function whose body is in another unit (read.cpp), and that function
// calls get(), pure virtual during the construction. The summary of read
// says so. Found in a review (support matrix, tu/pure_virtual).
#include "port.hpp"

struct ViaOtherTu : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction (through 'read')
  ViaOtherTu() : cached(0) { cached = read(*this); }
};

// rules: STN-115
// expect: not-stone: calls pure virtual 'Port::get' on the object under construction or destruction (through 'ViaMember::helper')
ViaMember::ViaMember() : cached(0) { cached = helper(); }

// Ett annat objekt än det som byggs går bra.
struct Reads : Port {
  unsigned cached;
  // rules: STN-115
  // expect: stone: assuming dispatch Port::get
  explicit Reads(const Port& other) : cached(read(other)) {}
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return cached; }
};

struct Impl final : ViaOtherTu {
  // rules: STN-52
  // expect: stone
  unsigned get() const override { return 7; }
};
