#include "geo.hpp"
#include <memory>
int w_tuple() {
  auto t = std::make_unique<std::tuple<geo::P>>();
  geo::set_tuple(*t, 7);
  return std::get<0>(*t).v;
}
int w_inline(int x) { return x / geo::divisor(); }
int w_variant(std::variant<geo::P, int>& t) { geo::set_variant(t, 7); return 7; }
int w_constexpr(int x) { return geo::offset(x); }
int w_template(int x) { return geo::adjust(x); }
