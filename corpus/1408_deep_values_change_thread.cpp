// STN-190, STN-250: a value type that borrows nothing may change thread,
// however deeply its values are nested; a pointer at any depth still
// borrows.

// std-trust: builtin
#include <future>

struct Cell {
  int v = 0;
};
struct Grid {
  Cell cells[1][1][1][1][1][1][1][1][1][1];
};

// rules: STN-190, STN-250
// expect: stone
int first(Grid g) { return g.cells[0][0][0][0][0][0][0][0][0][0].v; }

// rules: STN-190, STN-250
// expect: stone: assuming std::async
int grid_to_task() {
  Grid g;
  auto f = std::async(std::launch::async, first, g);
  return f.get();
}

struct L0 {
  int v = 0;
};
struct L1 { L0 in; };
struct L2 { L1 in; };
struct L3 { L2 in; };
struct L4 { L3 in; };
struct L5 { L4 in; };
struct L6 { L5 in; };
struct L7 { L6 in; };
struct L8 { L7 in; };
struct L9 { L8 in; };
struct L10 { L9 in; };

// rules: STN-190, STN-250
// expect: stone
int innermost(L10 l) { return l.in.in.in.in.in.in.in.in.in.in.v; }

// rules: STN-190, STN-250
// expect: stone: assuming std::async
int nested_to_task() {
  L10 l;
  auto f = std::async(std::launch::async, innermost, l);
  return f.get();
}

struct Spot {
  int* at = nullptr;
};
struct Map {
  Spot spots[1][1][1][1][1][1][1][1][1][1];
};

// rules: STN-190, STN-250
// expect: stone
int pointing(Map m) { return m.spots[0][0][0][0][0][0][0][0][0][0].at != nullptr ? 1 : 0; }

// rules: STN-190, STN-250
// expect: not-stone: calls std::async with the argument m of type Map, which may not change thread: it borrows
int pointers_to_task() {
  Map m;
  auto f = std::async(std::launch::async, pointing, m);
  return f.get();
}
