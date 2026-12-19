// pork-args: --silver
// std-trust: builtin
//
// SLV-171: std::transform_reduce over one range and std::reduce, with
// std::plus. The terms
// may be grouped in any order ([numerics.defns], GENERALIZED_SUM), so the
// sum of the positive terms and the sum of the negative ones shall not
// overflow, even where adding from the left would not.

#include <algorithm>
#include <array>
#include <cassert>
#include <climits>
#include <execution>
#include <functional>
#include <numeric>
#include <string>
#include <vector>
#include <pork/annotations.hpp>

namespace generalized_sum {

// Each term is 0..36 and init is 1: the sum is 1..145 in any grouping.
// rules: SLV-171
// expect: silver: assuming
int bounded(std::array<int, 4> q) {
    int s = std::transform_reduce(q.begin(), q.end(), 1, std::plus<int>{}, [](int e) {
        int b = std::clamp(e, -6, 6);
        return b * b;
    });
    assert(s >= 1 && s <= 145);
    return s;
}

// rules: SLV-171
// expect: silver: assuming
long bounded_vector(const std::vector<long>& q) {
    PORK_PRE(q.size() <= 3);
    return std::transform_reduce(q.begin(), q.end(), 0L, std::plus<>{}, [](long e) { return std::clamp(e, -9L, 9L); });
}

// Four sixes give 145: the bound 144 does not hold.
// rules: SLV-171
// expect: stone: not silver: assertion 's >= 1 && s <= 144'
int bounded_too_tight(std::array<int, 4> q) {
    int s = std::transform_reduce(q.begin(), q.end(), 1, std::plus<int>{}, [](int e) {
        int b = std::clamp(e, -6, 6);
        return b * b;
    });
    assert(s >= 1 && s <= 144);
    return s;
}

// From the left, -1 + top + 1 does not overflow; top + 1 first does, and
// the standard allows that grouping.
// rules: SLV-171
// expect: stone: not silver: arithmetic overflow in 'std::transform_reduce'
int regrouped(int top) {
    PORK_PRE(top >= 2147483646);
    std::array<int, 2> q{top, 1};
    return std::transform_reduce(q.begin(), q.end(), -1, std::plus<int>{}, [](int e) { return e; });
}

// rules: SLV-171
// expect: stone: not silver: cannot translate to C: std::transform_reduce with an operation other than std::plus
int product(std::array<int, 3> q) {
    return std::transform_reduce(q.begin(), q.end(), 1, std::multiplies<int>{}, [](int e) { return e % 3; });
}

}  // namespace generalized_sum

// --- std::reduce ----------------------------------------------------------

// Without init, with init, with std::plus<int> and std::plus<>.
// rules: SLV-171
// expect: silver: std::reduce
int reduce_forms() {
  std::vector<int> v{1, -2, 3, 4};
  int a = std::reduce(v.begin(), v.end());
  int b = std::reduce(v.begin(), v.end(), 3);
  int c = std::reduce(v.begin(), v.end(), 3, std::plus<int>{});
  int d = std::reduce(v.begin(), v.end(), 3, std::plus<>{});
  assert(a == 6 && b == 9 && c == 9 && d == 9);
  return a;
}

// Mixed signs in an array, init other than zero.
// rules: SLV-171
// expect: silver: std::reduce
int reduce_mixed_signs(std::array<int, 4> a) {
  PORK_PRE(a[0] >= -100 && a[0] <= 100 && a[1] >= -100 && a[1] <= 100 && a[2] >= -100 && a[2] <= 100 &&
           a[3] >= -100 && a[3] <= 100);
  int s = std::reduce(a.begin(), a.end(), 7);
  assert(s >= -393 && s <= 407);
  return s;
}

// rules: SLV-171
// expect: silver: std::reduce
int reduce_empty() {
  std::array<int, 4> a{1, 2, 3, 4};
  int s = std::reduce(a.begin(), a.begin(), 5);
  assert(s == 5);
  return s + a[0];
}

// Adding from the left never overflows, but INT_MAX + 1 is a grouping
// the standard allows.
// rules: SLV-171
// expect: stone: not silver: arithmetic overflow in 'std::reduce': a grouping of the terms the standard allows ([numerics.defns]) overflows
int reduce_regrouped_max() {
  std::array<int, 3> a{INT_MAX, -1, 1};
  return std::reduce(a.begin(), a.end(), 0);
}

// rules: SLV-171
// expect: stone: not silver: arithmetic overflow in 'std::reduce': a grouping of the terms the standard allows ([numerics.defns]) overflows
int reduce_regrouped_min() {
  std::array<int, 3> a{INT_MIN, 1, -1};
  return std::reduce(a.begin(), a.end(), 0);
}

// rules: SLV-171
// expect: stone: not silver: assertion 's == 6'
int reduce_wrong_sum() {
  std::array<int, 3> a{1, 2, 3};
  int s = std::reduce(a.begin(), a.end(), 1);
  assert(s == 6);
  return s;
}

// A wider init: two int elements may be added in int.
// rules: SLV-171
// expect: stone: not silver: cannot translate to C: std::reduce over elements of another type than init (not translated yet)
long long reduce_wider_init() {
  std::array<int, 2> a{INT_MAX, 1};
  return std::reduce(a.begin(), a.end(), 0LL);
}

// A lambda that adds: commutative and associative, but it overflows for
// some values of int, so the check of the operation fails; std::plus is
// the form whose sums are proved.
// rules: SLV-171
// expect: stone: not silver: arithmetic overflow on signed + in x + y
// expect[esbmc]: stone: not silver: arithmetic overflow on signed +
int reduce_lambda() {
  std::array<int, 3> a{1, 2, 3};
  return std::reduce(a.begin(), a.end(), 0, [](int x, int y) { return x + y; });
}

// --- std::transform_reduce over two ranges -------------------------------

// The products of two vectors with init 10: 4 + 10 + 18 + 10.
// rules: SLV-171
// expect: silver: std::transform_reduce
int dot_vectors() {
  std::vector<int> a{1, 2, 3};
  std::vector<int> b{4, 5, 6};
  int r = std::transform_reduce(a.begin(), a.end(), b.begin(), 10);
  assert(r == 42);
  return r;
}

// Two reads of the same array, the second one step ahead.
// rules: SLV-171
// expect: silver: std::transform_reduce
int dot_same_array() {
  std::array<int, 4> a{1, 2, 3, 4};
  auto second = a.begin() + 1;
  auto last = a.begin() + 3;
  int r = std::transform_reduce(a.begin(), last, second, 0);
  assert(r == 1 * 2 + 2 * 3 + 3 * 4);
  return r;
}

// The second range shifted by one: 2 + 3 + 4, not 1 + 2 + 3 + 4.
// rules: SLV-171
// expect: stone: not silver: assertion 'r == 10'
int dot_shifted_by_one() {
  std::array<int, 4> a{1, 2, 3, 4};
  std::array<int, 4> ones{1, 1, 1, 1};
  auto first = ones.begin() + 1;
  auto second = a.begin() + 1;
  int r = std::transform_reduce(first, ones.end(), second, 0);
  assert(r == 10);
  return r;
}

// rules: SLV-171
// expect: silver: std::transform_reduce
int dot_empty() {
  std::array<int, 3> a{1, 2, 3}, b{4, 5, 6};
  int r = std::transform_reduce(a.begin(), a.begin(), b.begin(), 7);
  assert(r == 7);
  return r + b[0];
}

// rules: SLV-171
// expect: stone: not silver: precondition of 'std::transform_reduce': [first2, first2 + (last1 - first1)) is a valid range
int dot_second_too_short() {
  std::vector<int> a{1, 2, 3};
  std::vector<int> b{4, 5};
  return std::transform_reduce(a.begin(), a.end(), b.begin(), 0);
}

// One product overflows on its own.
// rules: SLV-171
// expect: stone: not silver: arithmetic overflow on signed *
int dot_product_overflows() {
  std::array<int, 2> a{100000, 1}, b{100000, 1};
  return std::transform_reduce(a.begin(), a.end(), b.begin(), 0);
}

// Every product fits and adding from the left fits, but the two large
// products added first do not.
// rules: SLV-171
// expect: stone: not silver: arithmetic overflow in 'std::transform_reduce': a grouping of the terms the standard allows ([numerics.defns]) overflows
int dot_regrouped() {
  std::array<int, 3> a{46340, 46340, 1}, b{46340, 46340, -1};
  return std::transform_reduce(a.begin(), a.end(), b.begin(), -2147395600);
}

// The pairs in order: x from the first range, y from the second.
// rules: SLV-171
// expect: silver: std::transform_reduce
int pair_differences() {
  std::array<int, 3> a{1, 2, 3}, b{4, 5, 6};
  int r = std::transform_reduce(a.begin(), a.end(), b.begin(), 0, std::plus<>{}, [](int x, int y) { return x - y; });
  assert(r == -9);
  return r;
}

// int products added into a long long: two of them may be added in int.
// rules: SLV-171
// expect: stone: not silver: cannot translate to C: std::transform_reduce over elements whose product does not have the type of init (not translated yet)
long long dot_wider_init() {
  std::array<int, 2> a{1, 2}, b{3, 4};
  return std::transform_reduce(a.begin(), a.end(), b.begin(), 0LL);
}

// --- An operation of its own ---------------------------------------------

// The maximum of the halves, from INT_MIN: the same for every grouping and
// order of three values.
// rules: SLV-171
// expect: silver: std::transform_reduce
int max_of_halves(std::array<int, 3> v) {
  PORK_PRE(v[0] > -1000 && v[0] < 1000 && v[1] > -1000 && v[1] < 1000 && v[2] > -1000 && v[2] < 1000);
  auto larger = [](int x, int y) { return x > y ? x : y; };
  int m = std::transform_reduce(v.begin(), v.end(), INT_MIN, larger, [](int n) { return n / 2; });
  int a = v[0] / 2, b = v[1] / 2, c = v[2] / 2;
  assert(m == larger(larger(a, b), c) && m == larger(a, larger(b, c)) && m == larger(larger(b, c), a) &&
         m == larger(larger(c, a), b) && m == larger(larger(a, c), b) && m == larger(c, larger(b, a)));
  return m;
}

// Negative values with init 0: init is one of the terms.
// rules: SLV-171
// expect: silver: std::transform_reduce
int max_with_init() {
  std::array<int, 3> v{-4, -6, -8};
  int m = std::transform_reduce(v.begin(), v.end(), 0, [](int x, int y) { return x > y ? x : y; }, [](int n) { return n; });
  assert(m == 0);
  return m;
}

// Equal maxima.
// rules: SLV-171
// expect: silver: std::transform_reduce
int max_twice() {
  std::vector<int> v{7, 3, 7};
  int m = std::transform_reduce(v.begin(), v.end(), INT_MIN, [](int x, int y) { return x < y ? y : x; },
                                [](int n) { return n; });
  assert(m == 7);
  return m;
}

// rules: SLV-171
// expect: stone: not silver: assertion 'm == 4'
int max_wrong() {
  std::array<int, 3> v{-2, 7, 3};
  int m = std::transform_reduce(v.begin(), v.end(), 0, [](int x, int y) { return x > y ? x : y; },
                                [](int n) { return n / 2; });
  assert(m == 4);
  return m;
}

// Subtraction depends on the grouping and the order: no one result.
// rules: SLV-171
// expect: stone: not silver: the operation of 'std::transform_reduce' is not shown commutative and associative for all values
int subtracted() {
  std::array<int, 3> v{1, 2, 3};
  return std::transform_reduce(v.begin(), v.end(), 0, [](int x, int y) { return x - y; }, [](int n) { return n; });
}

// std::reduce with a lambda: the minimum, and a bitwise or.
// rules: SLV-171
// expect: silver: std::reduce
int reduce_minimum() {
  std::array<int, 3> v{5, -2, 9};
  int m = std::reduce(v.begin(), v.end(), INT_MAX, [](int x, int y) { return x < y ? x : y; });
  assert(m == -2);
  return m;
}

// rules: SLV-171
// expect: silver: std::reduce
int reduce_bits() {
  std::array<int, 3> v{1, 2, 4};
  int m = std::reduce(v.begin(), v.end(), 0, [](int x, int y) { return x | y; });
  assert(m == 7);
  return m;
}

// --- std::reduce with an execution policy ---------------------------------

// The same sum under every policy: any grouping and order of the terms.
// rules: STN-204, SLV-171
// expect: silver: std::reduce
int policies_agree() {
  std::array<int, 4> marks{3, 1, 3, 2};
  int s = std::reduce(std::execution::seq, marks.begin(), marks.end(), 0);
  int p = std::reduce(std::execution::par, marks.begin(), marks.end(), 0);
  int u = std::reduce(std::execution::unseq, marks.begin(), marks.end(), 0);
  int pu = std::reduce(std::execution::par_unseq, marks.begin(), marks.end(), 0);
  assert(s == 9 && p == 9 && u == 9 && pu == 9);
  return p;
}

// rules: STN-204, SLV-171
// expect: stone: not silver: assertion 'total != 9'
int policies_wrong() {
  std::array<int, 4> marks{3, 1, 3, 2};
  int total = std::reduce(std::execution::par_unseq, marks.begin(), marks.end(), 0);
  assert(total != 9);
  return total;
}

// Another init, with std::plus<>, and none (T()).
// rules: STN-204, SLV-171
// expect: silver: std::reduce
int policy_inits() {
  std::array<int, 4> marks{3, 1, 3, 2};
  int shifted = std::reduce(std::execution::par, marks.begin(), marks.end(), -9, std::plus<>{});
  int plain = std::reduce(std::execution::unseq, marks.begin(), marks.end());
  assert(shifted == 0 && plain == 9);
  return shifted;
}

// rules: STN-204, SLV-171
// expect: silver: std::reduce
int policy_empty(std::vector<int>& marks) {
  marks.clear();
  int total = std::reduce(std::execution::par, marks.begin(), marks.end(), 4);
  assert(total == 4);
  return total;
}

// Adding from the left fits; the grouping INT_MAX + 1 does not.
// rules: STN-204, SLV-171
// expect: stone: not silver: arithmetic overflow in 'std::reduce': a grouping of the terms the standard allows
int policy_regrouped() {
  std::array<int, 3> marks{INT_MAX, -1, 1};
  return std::reduce(std::execution::par, marks.begin(), marks.end(), 0);
}

// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::reduce' is 'marks[*]' to 'other[*]', which are not known to be the same object
int policy_across(std::vector<int>& marks, std::vector<int>& other) {
  return std::reduce(std::execution::par, marks.begin(), other.end(), 0);
}

// rules: STN-204
// expect: not-stone: calls std::reduce with an execution policy and an operation other than std::plus over scalars: only a built-in + runs in several threads at once (STN-204)
std::string policy_strings(const std::vector<std::string>& words) {
  return std::reduce(std::execution::par, words.begin(), words.end(), std::string());
}

// rules: STN-79
// expect: not-stone: lambda argument of 'std::reduce', which may call it after it returns or in another thread (STN-79)
int policy_lambda(const std::vector<int>& marks) {
  return std::reduce(std::execution::par, marks.begin(), marks.end(), 0, [](int x, int y) { return x + y; });
}

