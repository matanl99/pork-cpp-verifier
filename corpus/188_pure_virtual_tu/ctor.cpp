// STN-115 över TU-gränsen: när objektet under konstruktion går till en
// funktion vars kropp inte finns i TU:n syns inte vad den gör med det, och
// read anropar get() (ren virtuell under konstruktionen). Hittat i en
// granskning (testsamlingen, tu/pure_virtual).
#include "port.hpp"

struct ViaOtherTu : Port {
  unsigned cached;
  // rules: STN-115
  // expect: not-stone: passes the object under construction or destruction to 'read', whose body is not in this translation unit
  ViaOtherTu() : cached(0) { cached = read(*this); }
};

// rules: STN-115
// expect: not-stone: passes the object under construction or destruction to 'ViaMember::helper', whose body is not in this translation unit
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
