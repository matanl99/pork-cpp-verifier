#include <pork/annotations.hpp>

struct Point {
  float x, y;
};

// The helpers are used in this file only, so they are in an unnamed
// namespace. docs/provable_code.md shows how to check whether your
// compiler inlines them.
namespace {

// The part of the way already covered: in [0, 1) when done < whole.
float fraction(float done, float whole) {
  PORK_PRE(whole > 0.0F && whole <= 2.0e6F && done >= 0.0F && done < whole);
  PORK_POST(float r, r >= 0.0F && r < 1.0F);
  return done / whole;
}

// One coordinate moved part of the way from `from` towards `to`. The
// contract speaks about the two end points, which the caller knows, and
// promises a value between the same limits.
float between(float from, float to, float part) {
  PORK_PRE(from >= -1.0e4F && from <= 1.0e4F && to >= -1.0e4F && to <= 1.0e4F);
  PORK_PRE(part >= 0.0F && part < 1.0F);
  PORK_POST(float r, r >= -1.0e4F && r <= 1.0e4F);
  return from + (to - from) * part;
}

}  // namespace

// The caller holds no division and no product in its own proof.
Point toward(Point from, Point to, float done, float whole) {
  PORK_PRE(from.x >= -1.0e4F && from.x <= 1.0e4F && from.y >= -1.0e4F && from.y <= 1.0e4F);
  PORK_PRE(to.x >= -1.0e4F && to.x <= 1.0e4F && to.y >= -1.0e4F && to.y <= 1.0e4F);
  PORK_PRE(whole > 0.0F && whole <= 2.0e6F && done >= 0.0F && done < whole);
  PORK_POST(Point r, r.x >= -1.0e4F && r.x <= 1.0e4F && r.y >= -1.0e4F && r.y <= 1.0e4F);
  const float part = fraction(done, whole);
  return {between(from.x, to.x, part), between(from.y, to.y, part)};
}
