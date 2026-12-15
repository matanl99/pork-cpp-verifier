// pork-args: --silver
// std-trust: builtin
//
// memcpy from bytes into a struct of integers without padding (STN-39):
// every bit pattern is a value, and the proof sees the fields the bytes
// give (the C translation has the same layout).
#include <cstdint>
#include <cstring>

struct Header {
  std::uint16_t kind;
  std::uint16_t length;
};

struct Frame {
  Header header;
  std::uint8_t tag[4];
};

// rules: STN-39
// expect: silver: assuming std::memcpy
int per_kind(const std::uint8_t (&raw)[4]) {
  Header h;
  std::memcpy(&h, raw, sizeof h);
  return 1000 / (h.kind + 1);
}

// rules: STN-39
// expect: stone: not silver: division by zero
int per_length(const std::uint8_t (&raw)[4]) {
  Header h;
  std::memcpy(&h, raw, sizeof h);
  return 1000 / h.length;
}

// rules: STN-39
// expect: stone: not silver: division by zero
int last_tag(const std::uint8_t (&raw)[8]) {
  Frame f;
  std::memcpy(&f, raw, sizeof f);
  return 1000 / f.tag[3];
}

// rules: STN-39
// expect: silver: assuming std::memcpy
std::uint32_t round_trip(std::uint32_t w) {
  Header h;
  std::memcpy(&h, &w, sizeof h);
  std::uint32_t back;
  std::memcpy(&back, &h, sizeof back);
  return back;
}

struct Padded {
  std::uint8_t kind;
  std::uint32_t length;
};

// rules: STN-39
// expect: not-stone: memcpy into 'p' gives a value of type Padded, which has padding
int padded(const std::uint8_t (&raw)[8]) {
  Padded p;
  std::memcpy(&p, raw, sizeof p);
  return p.kind;
}
