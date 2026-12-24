#include "geo.hpp"
namespace geo {
int get(const P& p) { return p.v; }
void set(P& p, int x) { p.v = x; }
}

int geo::inspect(const Envelope& value) {
  return value.detail.color == Color::red ? 1 : 0;
}
