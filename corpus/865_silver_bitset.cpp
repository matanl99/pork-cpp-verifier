// pork-args: --silver
// std-trust: builtin
//
// std::bitset<N> as its N bits.

#include <bitset>
#include <cassert>

// rules: SLV-184
// expect: silver: assuming
bool operations() {
  std::bitset<8> a(0b1010u);
  std::bitset<8> b(0b0110u);
  std::bitset<8> c = a;
  c &= b;
  a.set(0);
  a.reset(1);
  const bool ok = c.to_ulong() == 2u && a.to_ulong() == 9u && (~b).count() == 6 && (b << 2).to_ulong() == 24u &&
                  (b >> 1) == std::bitset<8>(3u) && a.test(3) && !a.none() && b.any() && !b.all();
  assert(ok);
  return ok;
}

// rules: SLV-184
// expect: silver: assuming
bool count_of_a_parameter(const std::bitset<5>& v) {
  const bool ok = v.count() <= 5 && v[1] == v.test(1);
  assert(ok);
  return ok;
}

// rules: SLV-184
// expect: stone: not silver: std::bitset::test throws std::out_of_range: pos >= N
// expect[esbmc]: stone: not silver: array bounds violated
bool position_out_of_range(unsigned i) {
  std::bitset<4> v;
  return v.test(i);
}

// rules: SLV-184
// expect: stone: not silver: assertion 'ok'
bool shift_drops_the_bit() {
  std::bitset<4> b(1u);
  b <<= 3;
  const bool ok = b.to_ulong() == 4u;
  assert(ok);
  return ok;
}
