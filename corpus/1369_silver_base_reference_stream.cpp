// pork-args: --silver --no-warnings
// SLV-42: a standard stream is a root of its own, so printing does not
// change what a const base reference to a local refers to.
#include <iostream>

struct Tile {
  int width = 0;
};
struct Stone : Tile {
  int weight = 0;
};

// rules: SLV-42, SLV-46
// expect: silver: assuming
int printed_in_one_chain() {
  Stone s;
  s.width = 4;
  const Tile& t = s;
  std::cout << t.width << ' ' << t.width + 1 << '\n';
  return t.width;
}

// rules: SLV-42, SLV-46
// expect: silver: assuming
int printed_to_two_streams(const Stone& s) {
  const Tile& t = s;
  std::cerr << t.width;
  std::clog << t.width;
  return t.width;
}

// rules: SLV-42, SLV-46
// expect: stone: not silver (not supported yet): Silver does not handle const reference 't' to a base when it requires a copy, and an assignment may change
int changed_after_printing() {
  Stone s;
  s.width = 4;
  const Tile& t = s;
  std::cout << t.width;
  s.width = 9;
  return t.width;
}
