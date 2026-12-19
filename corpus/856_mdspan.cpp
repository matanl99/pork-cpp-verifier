// std-trust: builtin
//
// std::mdspan is a view: it borrows the elements its data handle points to.

#include <cstddef>
#include <mdspan>
#include <vector>

using Grid = std::mdspan<int, std::extents<std::size_t, 2, 3>>;

// rules: STN-243
// expect: stone: assuming
int sum(Grid g) {
  int s = 0;
  for (std::size_t i = 0; i < g.extent(0); ++i)
    for (std::size_t j = 0; j < g.extent(1); ++j) s += g[i, j];
  return s;
}

// rules: STN-191, STN-243
// expect: stone: assuming
int over_an_array() {
  int d[8]{1, 2, 3, 4, 5, 6, 7, 8};
  Grid g(d + 2);
  g[0, 0] = 0;
  return sum(g) + d[2];
}

// rules: STN-243
// expect: stone: assuming
int over_a_vector(int n) {
  std::vector<int> v(static_cast<std::size_t>(n) * 2);
  std::mdspan m(v.data(), n, 2);
  return static_cast<int>(m.size());
}

// rules: STN-191, STN-243
// expect: not-stone: unsupported cast: ArrayToPointerDecay
int array_too_small() {
  int d[5]{};
  Grid g(d);
  return g[0, 0];
}

// rules: STN-243
// expect: not-stone: loans: changes 'v' while 'g' borrows 'v[*]'
int vector_grows_under_it() {
  std::vector<int> v(6);
  Grid g(v.data());
  v.push_back(1);
  return g[0, 0];
}

// rules: STN-243
// expect: not-stone: loans: returns a loan of 'd[*]'
Grid escapes() {
  int d[6]{};
  return Grid(d);
}
