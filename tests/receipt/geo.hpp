#pragma once
namespace geo {
struct P {
#ifdef GEO_BIG
  int pad[64] = {};
#endif
  int v = 0;
};
int get(const P& p);
void set(P& p, int x);
}

namespace geo {
#ifdef GEO_ALT
using Count = unsigned;
enum class Color { red = 2 };
#else
using Count = int;
enum class Color { red = 1 };
#endif
struct Base { Count n; };
struct Detail { Color color; };
struct Envelope : Base { Detail detail; };
int inspect(const Envelope& value);
}
