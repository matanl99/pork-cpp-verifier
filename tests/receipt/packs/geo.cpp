#include "geo.hpp"
namespace geo {
void set_tuple(std::tuple<P>& t, int x) { std::get<0>(t).v = x; }
void set_variant(std::variant<P, int>& t, int x) { t = P{}; std::get<0>(t).v = x; }
void set_vector(std::vector<P>& t, int x) { if (!t.empty()) t[0].v = x; }
void set_pack(Pack<P>& t, int x) { std::get<0>(t.items).v = x; }
int scaled(int x) { return x * divisor(); }
}
int use_adjust(int x) { return geo::adjust(x); }
int use_offset(int x) { return geo::offset(x); }
