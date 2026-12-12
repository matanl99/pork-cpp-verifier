// STN-86: std::swap of two elements that may be the same object is
// defined for a trivially copyable type (copies of the bits), not for a
// type with its own move assignment or for arrays (swap_ranges, [alg.swap]).
// std-trust: builtin
#include <array>
#include <string>
#include <utility>
#include <vector>

struct Tile {
  int row;
  int col;
};

// rules: STN-86
// expect: stone: assuming std::swap
void exchange_tiles(std::vector<Tile>& board, std::size_t from, std::size_t to) {
  if (from < board.size() && to < board.size()) std::swap(board[from], board[to]);
}

// rules: STN-86
// expect: stone: assuming std::swap
void exchange_rows(std::vector<std::array<int, 3>>& grid, std::size_t a, std::size_t b) {
  if (a < grid.size() && b < grid.size()) std::swap(grid[a], grid[b]);
}

// rules: STN-86
// expect: not-stone: may be the same object and one is changed
void exchange_names(std::vector<std::string>& names, std::size_t a, std::size_t b) {
  if (a < names.size() && b < names.size()) std::swap(names[a], names[b]);
}

// rules: STN-86
// expect: not-stone: may be the same object and one is changed
void exchange_lines(int (&page)[4][8], int a, int b) { std::swap(page[a & 3], page[b & 3]); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"exchange_tiles", [] {
                  std::vector<Tile> b{{1, 2}, {3, 4}};
                  exchange_tiles(b, 0, 0);
                  exchange_tiles(b, 0, 1);
                  return b[0].row == 3 && b[1].col == 2 ? 0 : 1;
                }},
               {"exchange_rows", [] {
                  std::vector<std::array<int, 3>> g{{1, 2, 3}, {4, 5, 6}};
                  exchange_rows(g, 1, 1);
                  exchange_rows(g, 0, 1);
                  return g[0][0] == 4 ? 0 : 1;
                }})
#endif
