// pork-args: --silver
//
// SLV-131: the positions in an array that Stone permits (STN-191) in
// Silver. `*(a + k)` is element k, the loop `for (T* p = s; p != e; ++p)`
// an index loop with p the address of the element, and a range of two
// positions given to std::sort, std::fill, std::reverse or
// std::accumulate the same model as over a std::vector.

// std-trust: builtin
#include <algorithm>
#include <array>
#include <iterator>
#include <numeric>
#include <span>
#include <string>
#include <vector>

namespace apos {

struct Lamp {
  int lit;
};

// rules: SLV-131, STN-191
// expect: silver
int second_of_three() {
  const int r[3] = {4, 5, 6};
  return *(r + 1);
}

// rules: SLV-131, STN-191
// expect: silver
int lamps_on(const Lamp (&row)[3]) {
  int n = 0;
  for (const Lamp* p = row; p != row + 3; p++) n += p->lit != 0 ? 1 : 0;
  return n;
}

// rules: SLV-131, STN-191
// expect: silver: assuming std::begin, std::end
void clear_all(int (&r)[4]) {
  for (int* p = std::begin(r); p != std::end(r); ++p) *p = 0;
}

// rules: SLV-131, STN-191
// expect: silver
int inner_sevens(const int (&r)[5]) {
  int n = 0;
  for (const int* p = r + 1; p != r + 4; ++p) n += *p == 7 ? 1 : 0;
  return n;
}

// rules: SLV-131, STN-191
// expect: silver
int corner_of(const int (&grid)[2][3]) { return *(grid[1] + 2); }

// rules: SLV-131, STN-191
// expect: silver: assuming std::array
int lit_second(const std::array<Lamp, 2>& lamps) { return (lamps.data() + 1)->lit; }

// rules: SLV-131, STN-191
// expect: silver: assuming std::vector size <= 16
int positives(const std::vector<int>& v) {
  int n = 0;
  for (const int* p = v.data(); p != v.data() + v.size(); ++p) n += *p > 0 ? 1 : 0;
  return n;
}

// rules: SLV-131, STN-191
// expect: silver: assuming std::span size <= 16
int positives_in(std::span<const int> v) {
  int n = 0;
  for (const int* p = v.data(); p != v.data() + v.size(); ++p) n += *p > 0 ? 1 : 0;
  return n;
}

// rules: SLV-131, STN-191
// expect: silver: assuming
int dots(const std::string& text) {
  int n = 0;
  for (const char* p = text.data(); p != text.data() + text.size(); ++p) n += *p == '.' ? 1 : 0;
  return n;
}

// rules: SLV-131, STN-191
// expect: silver: assuming std::sort
int least_after_sort() {
  int r[4] = {8, 3, 9, 5};
  std::sort(r, r + 4);
  // analyzer: core.DivideZero: the analyzer does not follow std::sort; sorted, r[0] is 3 and the division is not reached
  return r[0] == 3 ? 0 : 1 / (r[0] - r[0]);
}

// rules: SLV-131, STN-191
// expect: silver: assuming std::end, std::fill
void blank_inside(int (&r)[5]) { std::fill(r + 1, std::end(r) - 1, 0); }

// rules: SLV-131, STN-191
// expect: silver: assuming std::accumulate
long sum_of_shorts(const short (&r)[4]) { return std::accumulate(r, r + 4, 0L); }

// rules: SLV-131, STN-191
// expect: silver: assuming std::reverse, std::vector size <= 16
void turn(std::vector<int>& v) { std::reverse(v.data(), v.data() + v.size()); }

// rules: SLV-131, STN-191
// expect: silver: assuming
void order_four(std::array<int, 4>& a) { std::sort(a.data(), a.data() + a.size()); }

// Silver still proves the rest of the function: four ints may overflow.
// rules: SLV-131, STN-191
// expect: stone: not silver: arithmetic overflow on signed +
int total_of(const int (&r)[4]) {
  int t = 0;
  for (const int* p = r; p != r + 4; ++p) t += *p;
  return t;
}

}  // namespace apos
