#include <pork/annotations.hpp>

#include <cstdint>
#include <string_view>

struct Velocity {
  float x, y;
};

float scaled_part(float x, float length, float speed) {
  PORK_PRE(length > 0.001F && length <= 2.0e6F && x >= -length && x <= length &&
           speed >= 0.0F && speed <= 20.0F);
  PORK_POST(float r, r >= -2.0F * speed && r <= 2.0F * speed);
  return x * (speed / length);
}

Velocity scale(float x, float y, float length, float speed) {
  PORK_PRE(length > 0.001F && length <= 2.0e6F && x >= -length && x <= length &&
           y >= -length && y <= length && speed >= 0.0F && speed <= 20.0F);
  PORK_POST(Velocity r, r.x >= -2.0F * speed && r.x <= 2.0F * speed &&
                        r.y >= -2.0F * speed && r.y <= 2.0F * speed);
  return {scaled_part(x, length, speed), scaled_part(y, length, speed)};
}

// A nonnegative magnitude or -1 for invalid input. The caller handles
// the optional sign and constructs any error message.
std::int64_t magnitude(std::string_view s) {
  PORK_PRE(s.size() <= 18);
  PORK_POST(std::int64_t r, r >= -1 && r < 1000000000000000000LL);
  if (s.empty()) return -1;
  std::int64_t value = 0;
  for (char c : s) {
    if (c < '0' || c > '9') return -1;
    value = value * 10 + (c - '0');
  }
  return value;
}

// Use a proof range only when partial coverage is useful.
unsigned split_product(unsigned short x, unsigned short y) {
  PORK_PROVED_FOR(y <= 10);
  PORK_POST(unsigned r, r == static_cast<unsigned>(x) * y);
  return (x & 255u) * y + (((x >> 8) * static_cast<unsigned>(y)) << 8);
}
