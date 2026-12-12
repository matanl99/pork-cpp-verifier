// STN-167: an iterator over a derived class converted to an iterator over
// its base points into the first element at the base's size. Stepping it
// is undefined ([expr.add]/6: the pointee type is not similar to the
// element type), so the value is no position in the container.
// std-trust: builtin
#include <array>

struct Piece {
  int edges = 0;
};
struct Tile : Piece {
  int corners = 0;
};

using PieceSlot = std::array<Piece, 4>::iterator;

// rules: STN-167
// expect: not-stone: an iterator's pointer is converted from struct Tile to struct Piece
int second_edges(std::array<Tile, 4>& tiles) {
  PieceSlot s = tiles.begin();
  ++s;
  return s->edges;
}

// rules: STN-167
// expect: stone: requires non-null 's'
int next_edges(PieceSlot s) { return (s + 1)->edges; }

// rules: STN-167
// expect: not-stone: an iterator's pointer is converted from struct Tile to struct Piece
int pass_as_base(std::array<Tile, 4>& tiles) { return next_edges(tiles.begin()); }

// rules: STN-167
// expect: not-stone: an iterator's pointer is converted from struct Tile to struct Piece
int assign_as_base(std::array<Tile, 4>& tiles) {
  PieceSlot s{};
  s = tiles.begin();
  s += 1;
  return 0;
}

// rules: STN-167
// expect: not-stone: an iterator's pointer is converted from struct Tile to struct Piece
int braced_as_base(std::array<Tile, 4>& tiles) {
  PieceSlot s{tiles.begin()};
  ++s;
  return 0;
}

// rules: STN-167
// expect: not-stone: an iterator's pointer is converted from struct Tile to struct Piece
int cast_as_base(std::array<Tile, 4>& tiles) {
  auto s = static_cast<PieceSlot>(tiles.begin());
  ++s;
  return 0;
}

// The same element type in an array of another size, and an added const,
// keep the element type.
// rules: STN-167
// expect: stone: assuming
int from_longer(std::array<Piece, 8>& pieces) {
  PieceSlot s = pieces.begin();
  ++s;
  return s->edges;
}

// rules: STN-167
// expect: stone: assuming
int through_const(std::array<Piece, 4>& pieces) {
  std::array<Piece, 4>::const_iterator s = pieces.begin();
  ++s;
  return s->edges;
}
