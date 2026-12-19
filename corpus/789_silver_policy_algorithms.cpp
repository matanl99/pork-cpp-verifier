// pork-args: --silver
// std-trust: builtin
//
// STN-204, SLV-157: std::fill, std::count and std::count_if with an
// execution policy. Stone allows them when the calls share nothing written;
// Silver then proves them as the calls without the policy. Each case
// compares the result with the one without the policy, or checks the last
// element, over empty ranges and ranges of 1, 24, 25 and 64 elements.

#include <algorithm>
#include <array>
#include <cassert>
#include <execution>
#include <stdexcept>
#include <vector>

// --- Same result as without the policy ------------------------------------

// rules: STN-204, SLV-157
// expect: silver: std::count_if
int sixty_four() {
  std::array<int, 64> cells{};
  std::fill(std::execution::par, cells.begin(), cells.end(), 7);
  auto sevens = std::count_if(std::execution::par, cells.begin(), cells.end(), [](int x) { return x == 7; });
  assert(sevens == 64 && cells[63] == 7);
  return cells[0];
}

// rules: STN-204, SLV-157
// expect: silver: std::count_if
long twenty_five(std::array<int, 25> cells) {
  auto par = std::count_if(std::execution::par_unseq, cells.begin(), cells.end(), [](int x) { return x > 3; });
  auto seq = std::count_if(cells.begin(), cells.end(), [](int x) { return x > 3; });
  assert(par == seq);
  return par;
}

// rules: STN-204, SLV-157
// expect: silver: std::count
long twenty_four(std::array<long, 24> cells, long probe) {
  auto par = std::count(std::execution::par, cells.begin(), cells.end(), probe);
  auto seq = std::count(cells.begin(), cells.end(), probe);
  assert(par == seq && par <= 24);
  return par;
}

// rules: STN-204, SLV-157
// expect: silver: std::count_if
long single(std::array<int, 1> cells) {
  std::fill(std::execution::seq, cells.begin(), cells.end(), -1);
  auto below = std::count_if(std::execution::unseq, cells.begin(), cells.end(), [](int x) { return x < 0; });
  assert(below == 1);
  return below;
}

// rules: STN-204, SLV-157
// expect: silver: std::vector
long emptied(std::vector<int>& cells) {
  cells.clear();
  std::fill(std::execution::par, cells.begin(), cells.end(), 1);
  long ones = std::count(std::execution::par, cells.begin(), cells.end(), 1);
  assert(ones == 0);
  return ones;
}

// A part: the elements before and after it keep their values.
// rules: STN-204, SLV-157
// expect: silver: std::count
long middle(std::array<int, 24> cells) {
  cells[3] = 0;
  std::fill(std::execution::par, cells.data() + 4, cells.data() + 20, 9);
  long nines = std::count(std::execution::par, cells.data() + 4, cells.data() + 20, 9);
  assert(nines == 16 && cells[19] == 9 && cells[3] == 0);
  return nines;
}

// A plain array, and a capture the predicate only reads.
// rules: STN-204, SLV-157
// expect: silver: std::count_if
long plain_array(int limit) {
  int cells[40] = {};
  cells[39] = limit;
  long under = std::count_if(std::execution::par, cells, cells + 40, [&limit](int x) { return x < limit; });
  assert(limit <= 0 || under == 39);
  return under;
}

// rules: STN-204, SLV-157
// expect: silver: std::count_if
long of_vector(const std::vector<int>& cells) {
  auto par = std::count_if(std::execution::par, cells.begin(), cells.end(), [](int x) { return x % 2 == 0; });
  assert(par >= 0 && static_cast<unsigned long>(par) <= cells.size());
  return par;
}

// --- Counterproofs ----------------------------------------------------------

// The last element is not written.
// rules: STN-204, SLV-157
// expect: stone: not silver: assertion 'cells[63] == 7'
int last_left() {
  std::array<int, 64> cells{};
  std::fill(std::execution::par, cells.begin(), cells.end() - 1, 7);
  assert(cells[63] == 7);
  return cells[0];
}

// The count runs to the array's true size, not the model's capacity.
// rules: STN-204, SLV-157
// expect: stone: not silver: assertion 'zeros <= 16'
long counted_past_capacity(std::array<int, 64> cells) {
  long zeros = std::count(std::execution::par, cells.begin(), cells.end(), 0);
  assert(zeros <= 16);
  return zeros;
}

// The value converted to each element.
// rules: STN-204, SLV-157
// expect: stone: not silver: integer conversion out of range
void narrowed(std::array<signed char, 4>& cells, int value) {
  std::fill(std::execution::par, cells.begin(), cells.end(), value);
}

// rules: STN-204
// expect: not-stone: calls std::count_if with an execution policy and a lambda that writes 'calls', captured by reference: the calls in other threads write it too (STN-204)
long shared_counter(const std::vector<int>& cells) {
  long calls = 0;
  std::count_if(std::execution::par, cells.begin(), cells.end(), [&calls](int x) {
    ++calls;
    return x == 0;
  });
  return calls;
}

// The value is an element of the range that is filled.
// rules: STN-204
// expect: not-stone: loans: operands 'cells[*]' and 'cells[*]' of the call to 'std::fill' may be the same object and one is changed
void from_own_element(std::vector<int>& cells) {
  std::fill(std::execution::par, cells.begin(), cells.end(), cells[0]);
}

// rules: STN-204
// expect: not-stone: calls std::fill with an execution policy over elements that are not objects of their own
void bits(std::vector<bool>& flags) {
  std::fill(std::execution::par, flags.begin(), flags.end(), true);
}

// rules: STN-204
// expect: not-stone: calls std::count_if with an execution policy over elements of type int *
long through_pointers(const std::vector<int*>& cells) {
  return std::count_if(std::execution::par, cells.begin(), cells.end(), [](const int* p) { return *p == 0; });
}

struct Pair {
  int a, b;
  // rules: STN-204
  // expect: silver
  bool operator==(const Pair&) const = default;
};

// rules: STN-204
// expect: not-stone: calls std::count with an execution policy over elements of type Pair and a value of type Pair: only a built-in comparison runs in several threads at once (STN-204)
long pairs(const std::vector<Pair>& cells) {
  return std::count(std::execution::par, cells.begin(), cells.end(), Pair{1, 2});
}

// A trivially copyable value of the element type is assigned as bytes.
// rules: STN-204, SLV-157
// expect: stone: not silver: cannot translate to C: std::fill with a non-scalar element type
void pairs_filled(std::vector<Pair>& cells) {
  std::fill(std::execution::par, cells.begin(), cells.end(), Pair{1, 2});
}

// An exception that leaves the predicate calls std::terminate under a
// policy; the verdict names the throw as without it.
// rules: STN-204
// expect: stone: not silver: throw std::invalid_argument is reachable
long negative_throws(const std::vector<int>& cells) {
  return std::count_if(std::execution::par, cells.begin(), cells.end(), [](int x) {
    if (x < 0) throw std::invalid_argument("negative");
    return x == 0;
  });
}
