// pork-args: --silver
//
// SLV-112: std::transform with one or two input sequences ([alg.transform]) and
// the <cctype> contracts for std::tolower and std::toupper (C 7.4/1: the
// argument is EOF or an unsigned char; the result depends on the locale, so
// it is only known to be in that range).

// std-trust: builtin
#include <algorithm>
#include <array>
#include <cassert>
#include <cctype>
#include <numeric>
#include <pork/annotations.hpp>
#include <string>
#include <vector>

// rules: SLV-112
// expect: silver: assuming
std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::tolower(c); });
  return s;
}

// rules: SLV-112
// expect: silver: assuming
std::string upper(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return std::toupper(c); });
  return s;
}

// A char may be negative: std::tolower's argument would be neither EOF nor
// an unsigned char.
// rules: SLV-112
// expect: stone: not silver: precondition of 'std::tolower': the argument is EOF or an unsigned char
std::string lower_signed(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), [](char c) { return std::tolower(c); });
  return s;
}

// Every element gets op's result, so out[0] is 1 or 2.
// rules: SLV-112
// expect: silver: assuming
int into_other(const std::vector<int>& v) {
  if (v.empty()) return 0;
  std::vector<int> out(v.size());
  std::transform(v.begin(), v.end(), out.begin(), [](int x) { return x > 0 ? 1 : 2; });
  return 10 / out[0];
}

// op runs on every element: x * 2 may overflow.
// rules: SLV-112
// expect: stone: not silver: arithmetic overflow
void doubled(std::vector<int>& v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x * 2; });
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': the destination holds [first, last)
void too_small(const std::vector<int>& v) {
  std::vector<int> out(1);
  std::transform(v.begin(), v.end(), out.begin(), [](int x) { return x / 2; });
}

// Shifted by one in the same vector: the order of the calls would matter.
// Stone's loan model already rejects it (Silver would check the overlap).
// rules: SLV-112, STN-62
// expect: not-stone: loans: iterator arguments 1 and 3 of 'std::transform' may point into the same object
void shifted(std::vector<int>& v) {
  if (v.size() < 2) return;
  std::transform(v.begin() + 1, v.end(), v.begin(), [](int x) { return x / 2; });
}

// rules: SLV-112
// expect: stone: not silver: cannot translate to C: std::transform with a lambda that captures by reference
void captured(std::vector<int>& v, const int& step) {
  std::transform(v.begin(), v.end(), v.begin(), [&](int x) { return x / step; });
}

// Over a std::array: its iterators are positions (STN-191), as for
// std::for_each, std::fill and std::sort. The result is not used.
// rules: SLV-112
// expect: silver: std::transform
int halve_array(std::array<int, 4> v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x / 2; });
  assert(v[0] <= 1073741823);
  return v[0];
}

// A bound one too tight: v[0] = INT_MAX gives 1073741823.
// rules: SLV-112
// expect: stone: not silver: assertion 'v[0] <= 1073741822'
int halve_array_wrong(std::array<int, 4> v) {
  std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x / 2; });
  assert(v[0] <= 1073741822);
  return v[0];
}

// Into another std::array, of another element type.
// rules: SLV-112
// expect: silver: std::transform
long low_bits(const std::array<int, 4>& in) {
  std::array<long, 4> out{};
  std::transform(in.begin(), in.end(), out.begin(), [](int x) { return x & 7; });
  assert(out[3] >= 0 && out[3] < 8);
  return out[3];
}

// With constants Stone sees the reach past the output (STN-191).
// rules: STN-191
// expect: not-stone: calls std::transform so that it may reach 4 positions from 'out.begin()'
int into_short_array() {
  std::array<int, 4> in{1, 2, 3, 4};
  std::array<int, 2> out{};
  std::transform(in.begin(), in.end(), out.begin(), [](int x) { return x; });
  return out[0];
}

struct Levels {
  std::array<short, 8> cells{};
  // rules: SLV-112
  // expect: silver: std::transform
  void halve() { std::transform(cells.begin(), cells.end(), cells.begin(), [](short c) { return c / 2; }); }
};

// rules: SLV-112
// expect: silver: std::transform
int levels() {
  Levels g;
  g.cells[7] = 9;
  g.halve();
  assert(g.cells[7] == 4 && g.cells[0] == 0);
  return g.cells[7];
}

// The result is a position in the destination: d_first + (last - first).
// rules: SLV-112, SLV-134
// expect: silver: std::transform
int array_end(std::array<int, 4> v) {
  auto e = std::transform(v.begin(), v.end(), v.begin(), [](int x) { return x & 3; });
  assert(e == v.end());
  return e == v.end() ? 1 : 0;
}

// A part of the input into a shifted part of another array: the elements
// outside it stay as they were.
// rules: SLV-112, SLV-134
// expect: silver: std::transform
int shifted_part() {
  std::array<int, 8> a{1, 2, 3, 4, 5, 6, 7, 8};
  std::array<int, 8> b{};
  auto first = a.begin() + 1;
  auto last = a.begin() + 4;
  auto dest = b.begin() + 2;
  auto e = std::transform(first, last, dest, [](int x) { return -x; });
  auto stop = b.begin() + 5;
  assert(e == stop);
  assert(b[1] == 0 && b[2] == -2 && b[4] == -4 && b[5] == 0);
  return b[2];
}

// rules: SLV-112, SLV-134
// expect: stone: not silver: assertion 'e == stop'
int shifted_part_wrong_end() {
  std::array<int, 8> a{1, 2, 3, 4, 5, 6, 7, 8};
  std::array<int, 8> b{};
  auto first = a.begin() + 1;
  auto last = a.begin() + 4;
  auto dest = b.begin() + 2;
  auto e = std::transform(first, last, dest, [](int x) { return -x; });
  auto stop = b.begin() + 4;
  assert(e == stop);
  return b[2];
}

// The array's own size, above --vector-bound: 64 elements.
// rules: SLV-112
// expect: silver: std::transform
int large_array() {
  std::array<int, 64> a{}, b{};
  a[63] = 8;
  auto first = a.begin() + 1;
  std::transform(first, a.end(), b.begin(), [](int x) { return x / 2; });
  assert(b[62] == 4 && b[63] == 0);
  return b[62];
}

// rules: SLV-112
// expect: stone: not silver: assertion 'a[24] == 6'
int large_array_wrong_last() {
  std::array<int, 25> a{};
  a[24] = 6;
  std::transform(a.begin(), a.end(), a.begin(), [](int x) { return x + 1; });
  assert(a[24] == 6);
  return a[24];
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': the destination holds [first, last)
int shifted_too_far(int k) {
  if (k < 1 || k > 2) return 0;
  std::array<int, 8> a{};
  std::array<int, 8> b{};
  auto dest = b.begin() + k;
  std::transform(a.begin(), a.end(), dest, [](int x) { return x; });
  return b[0];
}

// A reversed range of a std::array of known length: Stone sees it.
// rules: SLV-112, STN-191
// expect: not-stone: calls std::transform with a range of 'a' from element 3 to element 1
int reversed_range() {
  std::array<int, 8> a{};
  std::array<int, 8> b{};
  auto first = a.begin() + 3;
  auto last = a.begin() + 1;
  std::transform(first, last, b.begin(), [](int x) { return x; });
  return b[0];
}

// The same on a std::vector: the range is a value question, Silver's.
// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': [first, last) is a valid range
int reversed_vector_range(std::vector<int> a) {
  PORK_PRE(a.size() == 8);
  std::vector<int> b(8);
  auto first = a.begin() + 3;
  auto last = a.begin() + 1;
  std::transform(first, last, b.begin(), [](int x) { return x; });
  return b[0];
}

// --- The binary form: first1, last1, first2, d_first, op ---------------

// Weights 1, 2, 3, 4 on values in 0..25: the sum is at most 250.
// rules: SLV-112
// expect: silver: std::transform
int weighted(std::vector<int> a) {
  PORK_PRE(a.size() == 4);
  PORK_PRE(a[0] >= 0 && a[0] <= 25 && a[1] >= 0 && a[1] <= 25 && a[2] >= 0 && a[2] <= 25 && a[3] >= 0 && a[3] <= 25);
  std::vector<int> w{1, 2, 3, 4};
  std::transform(a.begin(), a.end(), w.begin(), a.begin(), [](int x, int k) { return x * k; });
  int sum = std::accumulate(a.begin(), a.end(), 0);
  assert(sum <= 250);
  return sum;
}

// The order of the arguments: op(first1[i], first2[i]), into a third array.
// rules: SLV-112
// expect: silver: std::transform
int pair_difference() {
  std::array<int, 4> a{10, 20, 30, 40};
  std::array<int, 4> b{1, 2, 3, 4};
  std::array<int, 4> d{};
  std::transform(a.begin(), a.end(), b.begin(), d.begin(), [](int x, int y) { return x - y; });
  assert(d[0] == 9 && d[3] == 36);
  return d[0];
}

// rules: SLV-112
// expect: stone: not silver: assertion 'd[0] == -9'
int pair_difference_swapped() {
  std::array<int, 2> a{10, 20};
  std::array<int, 2> b{1, 2};
  std::array<int, 2> d{};
  std::transform(a.begin(), a.end(), b.begin(), d.begin(), [](int x, int y) { return x - y; });
  assert(d[0] == -9);
  return d[0];
}

// The destination is first2 itself, and a generic lambda over two element
// types; the result is the end of the destination.
// rules: SLV-112, SLV-134
// expect: silver: std::transform
int into_second(std::array<long, 3> b) {
  PORK_PRE(b[0] >= 0 && b[0] < 100 && b[1] >= 0 && b[1] < 100 && b[2] >= 0 && b[2] < 100);
  std::array<int, 3> a{1, 2, 3};
  auto e = std::transform(a.begin(), a.end(), b.begin(), b.begin(), [](auto x, auto y) { return y - x; });
  assert(e == b.end());
  return b[0] >= -3 ? 1 : 0;
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': [first2, first2 + (last1 - first1)) is a valid range
int second_too_short() {
  std::vector<int> a{1, 2, 3};
  std::vector<int> b{1, 2};
  std::vector<int> d(3);
  std::transform(a.begin(), a.end(), b.begin(), d.begin(), [](int x, int y) { return x + y; });
  return d[0];
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::transform': the destination holds [first, last)
int destination_too_short() {
  std::vector<int> a{1, 2, 3};
  std::vector<int> b{1, 2, 3};
  std::vector<int> d(2);
  std::transform(a.begin(), a.end(), b.begin(), d.begin(), [](int x, int y) { return x + y; });
  return d[0];
}

// rules: SLV-112
// expect: stone: not silver: arithmetic overflow on signed *
int product_overflow(std::vector<int> a, std::vector<int> b) {
  PORK_PRE(a.size() == 2 && b.size() == 2);
  std::transform(a.begin(), a.end(), b.begin(), a.begin(), [](int x, int y) { return x * y; });
  return a[0];
}

// Only the last pair divides by zero.
// rules: SLV-112
// expect: stone: not silver: division by zero
int last_pair(std::array<int, 4> a) {
  std::array<int, 4> k{1, 1, 1, 0};
  std::array<int, 4> d{};
  std::transform(a.begin(), a.end(), k.begin(), d.begin(), [](int x, int y) { return (x & 1) + 100 / y; });
  return d[0];
}

// --- A function object as op --------------------------------------------

struct Clamp {
  int limit;
  // rules: SLV-112
  // expect: silver
  int operator()(int x) const { return x < limit ? x : limit; }
};

// Its own proof does not know k: the callers below do.
struct Scale {
  int k;
  // rules: SLV-112
  // expect: stone: not silver: arithmetic overflow on signed *
  int operator()(int x) const {
    PORK_PRE(x >= 0 && x < 1000);
    return x * k;
  }
};

struct Minus {
  // rules: SLV-112
  // expect: silver
  int operator()(int x, int y) const {
    PORK_PRE(x >= 0 && x < 1000 && y >= 0 && y < 1000);
    return x - y;
  }
};

struct Shared {
  int& limit;
  // rules: SLV-112
  // expect: silver
  int operator()(int x) const { return x < limit ? x : limit; }
};

// A temporary and a local object; the same as a lambda capturing a copy.
// rules: SLV-112
// expect: silver: std::transform
int clamp_temporary() {
  std::vector<int> v{2, 9};
  std::transform(v.begin(), v.end(), v.begin(), Clamp{5});
  assert(v[0] == 2 && v[1] == 5);
  return v[0];
}

// rules: SLV-112
// expect: silver: std::transform
int clamp_local() {
  std::vector<int> v{2, 9};
  Clamp c{4};
  std::transform(v.begin(), v.end(), v.begin(), c);
  assert(v[1] == 4 && c.limit == 4);
  return v[0];
}

// rules: SLV-112
// expect: silver: std::transform
int clamp_lambda() {
  std::vector<int> v{2, 9};
  int limit = 5;
  std::transform(v.begin(), v.end(), v.begin(), [limit](int x) { return x < limit ? x : limit; });
  assert(v[0] == 2 && v[1] == 5);
  return v[0];
}

// Two objects of the same type with different fields, one of them into a
// separate destination.
// rules: SLV-112
// expect: silver: std::transform
int two_clamps() {
  std::array<int, 2> a{2, 9};
  std::array<long, 2> b{};
  Clamp low{3}, high{8};
  std::transform(a.begin(), a.end(), b.begin(), high);
  std::transform(a.begin(), a.end(), a.begin(), low);
  assert(a[1] == 3 && b[1] == 8);
  return a[0];
}

// rules: SLV-112
// expect: stone: not silver: assertion 'a[1] == 3'
int two_clamps_mixed() {
  std::array<int, 2> a{2, 9};
  Clamp low{3}, high{8};
  std::transform(a.begin(), a.end(), a.begin(), high);
  assert(a[1] == 3);
  return a[0] + low.limit;
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'Scale::operator()'
int scale_out_of_range() {
  std::array<int, 2> a{1, 2000};
  std::transform(a.begin(), a.end(), a.begin(), Scale{2});
  return a[0];
}

// Only the second element overflows: 999 * 3000000.
// rules: SLV-112
// expect: stone: not silver: arithmetic overflow on signed *
int scale_overflow() {
  std::array<int, 2> a{1, 999};
  std::transform(a.begin(), a.end(), a.begin(), Scale{3000000});
  return a[0];
}

// rules: SLV-112
// expect: silver: std::transform
int minus_pairs() {
  std::array<int, 2> a{5, 7};
  std::array<int, 2> b{1, 2};
  std::transform(a.begin(), a.end(), b.begin(), a.begin(), Minus{});
  assert(a[0] == 4 && a[1] == 5);
  return a[0];
}

// A reference field shares state with the caller: not translated.
// rules: SLV-112
// expect: stone: not silver: cannot translate to C: std::transform with the function object Shared, which has a field that is not a scalar value (not translated yet)
int shared_limit() {
  std::array<int, 2> a{5, 7};
  int k = 6;
  std::transform(a.begin(), a.end(), a.begin(), Shared{k});
  return a[0];
}

// --- A capture by reference that is only read ---------------------------

// The limit changes between the lambda and the call: the lambda that
// captures by reference sees the new value, the copy the old one.
// rules: SLV-112
// expect: silver: std::transform
int limit_by_reference() {
  std::vector<int> v{8, 2};
  int limit = 6;
  auto cap = [&limit](int x) { return x < limit ? x : limit; };
  int before = cap(8);
  limit = 3;
  std::transform(v.begin(), v.end(), v.begin(), cap);
  assert(before == 6 && v[0] == 3 && v[1] == 2);
  return v[0];
}

// rules: SLV-112
// expect: silver: std::transform
int limit_by_copy() {
  std::vector<int> v{8, 2};
  int limit = 6;
  auto cap = [limit](int x) { return x < limit ? x : limit; };
  limit = 3;
  std::transform(v.begin(), v.end(), v.begin(), cap);
  assert(v[0] == 6 && v[1] == 2);
  return v[0] + limit;
}

// rules: SLV-112
// expect: stone: not silver: assertion 'v[0] == before'
int limit_by_reference_old_value() {
  std::vector<int> v{8, 2};
  int limit = 6;
  auto cap = [&limit](int x) { return x < limit ? x : limit; };
  int before = cap(8);
  limit = 3;
  std::transform(v.begin(), v.end(), v.begin(), cap);
  assert(v[0] == before);
  return v[0];
}

// rules: SLV-112
// expect: silver: std::transform
int limit_unchanged() {
  std::array<int, 3> a{1, 5, 9};
  int limit = 4;
  std::transform(a.begin(), a.end(), a.begin(), [&](int x) { return x < limit ? x : limit; });
  assert(a[2] == 4 && limit == 4);
  return a[0];
}

// A write to a capture by reference depends on the order of the calls.
// rules: SLV-112
// expect: stone: not silver: cannot translate to C: std::transform with a lambda that captures by reference (the order of the calls is not fixed)
int count_calls() {
  std::array<int, 3> a{1, 5, 9};
  int count = 0;
  std::transform(a.begin(), a.end(), a.begin(), [&count](int x) {
    ++count;
    return x;
  });
  return count;
}

// rules: SLV-112
// expect: stone: not silver: cannot translate to C: std::transform with a lambda that captures by reference (the order of the calls is not fixed)
int count_calls_inside() {
  std::array<int, 3> a{1, 5, 9};
  int k = 1;
  std::transform(a.begin(), a.end(), a.begin(), [&k](int x) {
    auto bump = [&k] { ++k; };
    bump();
    return x;
  });
  return k;
}

// Reading the range that is written: Stone's loans reject it.
// rules: SLV-112
// expect: not-stone: loans: operands 'a[*]' and 'a' of the call to 'std::transform' may be the same object and one is changed
int read_written_range() {
  std::array<int, 3> a{1, 5, 9};
  std::transform(a.begin(), a.end(), a.begin(), [&a](int x) { return x + a[0]; });
  return a[0];
}

// --- Both inputs in one array ----------------------------------------------

// The binary form reads the same range twice: first1 and first2 may be the
// same position, as both are only read ([alg.transform]).
// rules: STN-77, SLV-112
// expect: silver: std::transform
int doubled_by_pairs() {
  std::array<int, 4> src{3, 1, 3, 2};
  std::array<int, 4> dst{};
  std::transform(src.begin(), src.end(), src.begin(), dst.begin(), [](int p, int q) { return p + q; });
  assert(dst[3] == 4 && dst[0] == 6);
  return dst[3];
}

// rules: STN-77, SLV-112
// expect: stone: not silver: assertion 'dst[3] != 4'
int doubled_by_pairs_wrong() {
  std::array<int, 4> src{3, 1, 3, 2};
  std::array<int, 4> dst{};
  std::transform(src.begin(), src.end(), src.begin(), dst.begin(), [](int p, int q) { return p + q; });
  assert(dst[3] != 4);
  return dst[3];
}

// Neighbours: the second input one position later in the same vector.
// rules: STN-77, SLV-112
// expect: silver: std::transform
int neighbour_steps(std::vector<int>& marks, std::vector<int>& steps) {
  PORK_PRE(marks.size() == 3 && steps.size() == 3);
  marks[0] = 2;
  marks[1] = 7;
  marks[2] = 11;
  std::transform(marks.begin(), marks.end() - 1, marks.begin() + 1, steps.begin(), [](int p, int q) { return q - p; });
  assert(steps[0] == 5 && steps[1] == 4);
  return steps[1];
}

// The result may be first2 itself, so squares in place are allowed.
// rules: STN-77, SLV-112
// expect: silver: std::transform
int squared_in_place(std::array<int, 3> cells) {
  PORK_PRE(cells[0] > -100 && cells[0] < 100 && cells[1] > -100 && cells[1] < 100 && cells[2] > -100 && cells[2] < 100);
  std::transform(cells.begin(), cells.end(), cells.begin(), cells.begin(), [](int p, int q) { return p * q; });
  assert(cells[2] >= 0);
  return cells[2];
}

// The output shifted into the inputs stays rejected.
// rules: STN-77
// expect: not-stone: loans: iterator arguments 1 and 4 of 'std::transform' may point into the same object
void running_into_input(std::vector<int>& marks) {
  if (marks.size() < 2) return;
  std::transform(marks.begin(), marks.end() - 1, marks.begin(), marks.begin() + 1, [](int p, int q) { return p + q; });
}

// rules: STN-77
// expect: not-stone: loans: iterator arguments 3 and 4 of 'std::transform' may point into the same object
void into_second_shifted(std::vector<int>& marks, std::vector<int>& other) {
  if (other.size() < marks.size() + 1) return;
  std::transform(marks.begin(), marks.end(), other.begin() + 1, other.begin(), [](int p, int q) { return p + q; });
}

// An operation that changes an input stays rejected.
// rules: STN-189
// expect: not-stone: calls std::transform with 'lambda at line
void clears_input(std::vector<int>& marks, std::vector<int>& other) {
  std::transform(marks.begin(), marks.end(), marks.begin(), other.begin(), [](int& p, int q) {
    p = 0;
    return q;
  });
}


// rules: SLV-112
// expect: silver: assuming std::isalpha, std::isdigit, std::isspace, std::isxdigit
bool classify_byte(unsigned char c) {
  return std::isspace(c) != 0 || std::isalpha(c) != 0 || std::isdigit(c) != 0 || std::isxdigit(c) != 0;
}

// rules: SLV-112
// expect: stone: not silver: precondition of 'std::isspace': the argument is EOF or an unsigned char
int classify_int(int c) { return std::isspace(c); }
