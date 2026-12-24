#include "geo.hpp"
#include <vector>
int write_it() {
  std::vector<geo::P> v(1);
  geo::set(v[0], 7);
  return v[0].v;
}

int inspect_it(const geo::Envelope& value) { return geo::inspect(value); }
