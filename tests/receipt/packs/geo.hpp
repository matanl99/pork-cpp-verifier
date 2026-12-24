#pragma once
#include <tuple>
#include <variant>
#include <vector>
namespace geo {
struct P {
#ifdef GEO_BIG
  int pad[64] = {};
#endif
  int v = 0;
};
void set_tuple(std::tuple<P>& t, int x);
void set_variant(std::variant<P, int>& t, int x);
void set_vector(std::vector<P>& t, int x);
template <class... T> struct Pack { std::tuple<T...> items; };
void set_pack(Pack<P>& t, int x);
struct Holder { P* p = nullptr; };
int P::* member();
inline int divisor() {
#ifdef GEO_BIG
  return 0;
#else
  return 1;
#endif
}
int scaled(int x);
}

namespace geo {
constexpr int offset(int x) {
#ifdef GEO_BIG
  return x + 1;
#else
  return x;
#endif
}
template <typename T> T adjust(T x) {
#ifdef GEO_BIG
  return x + 1;
#else
  return x;
#endif
}
}
