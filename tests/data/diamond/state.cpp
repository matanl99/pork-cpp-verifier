#include <pork/annotations.hpp>
void clear(int& x){ x=0; }
PORK_EQUIVALENT(clear) void reset(int& x){ x=0; }
PORK_EQUIVALENT(clear) void skip(int& x){ (void)x; }
struct Pair {
  int a;
  int b;
  int first() { a=1; return 0; }
  PORK_EQUIVALENT(&Pair::first) int second(){b=1; return 0;}
  PORK_EQUIVALENT(&Pair::first) int third(){a=1; return 0;}
};
void zero(Pair& p){p.a=0;}
PORK_EQUIVALENT(zero) void both(Pair& p){p.a=0;p.b=0;}
void assign(int& a,int& b){a=b;}
PORK_EQUIVALENT(assign) void move_to(int& a,int& b){a=b;}
