// STN-204: std::for_each, std::for_each_n and std::transform with an
// execution policy call their function from several threads at once. Such a
// call is Stone when every call writes only its own element and its own
// locals: the function writes nothing it captures by reference, the elements
// are objects of their own that reach no object in common, and what the
// function calls reaches no state shared by every thread. The aliasing rules
// at the call apply as without the policy (Silver: SLV-157, 712). No runs
// here: libstdc++ runs a parallel algorithm on TBB, and ThreadSanitizer sees
// no synchronization in a TBB not built with it, so a correct run warns too.
// std-trust: builtin
#include <algorithm>
#include <cmath>
#include <execution>
#include <iostream>
#include <map>
#include <memory>
#include <span>
#include <string>
#include <vector>

// rules: STN-204
// expect: stone
void scale(int& x) { x = x * 3; }
// rules: STN-204
// expect: stone
int halve(int x) { return x / 2; }
// rules: STN-204
// expect: stone
void accumulate_into(long& total, int x) { total = total + x; }

// Each call writes its own element.
// rules: STN-204
// expect: stone: assuming
void double_all(std::vector<int>& v) {
  std::for_each(std::execution::par, v.begin(), v.end(), [](int& x) { x = x * 2; });
}

// A function of the program by name, and a helper called from the lambda.
// rules: STN-204
// expect: stone: assuming
void scale_all(std::vector<int>& v) {
  std::for_each(std::execution::par_unseq, v.begin(), v.end(), scale);
  std::for_each(std::execution::par, v.begin(), v.end(), [](int& x) { scale(x); });
}

// transform into another vector, and in place (result == first).
// rules: STN-204
// expect: stone: assuming
void halves(const std::vector<int>& v, std::vector<int>& out) {
  std::transform(std::execution::par, v.begin(), v.end(), out.begin(), halve);
  std::transform(std::execution::unseq, out.begin(), out.end(), out.begin(), [](int x) { return x + 1; });
}

// Two input ranges; the output is the second one.
// rules: STN-204
// expect: stone: assuming
void add_into(const std::vector<int>& a, std::vector<int>& b) {
  std::transform(std::execution::par, a.begin(), a.end(), b.begin(), b.begin(), [](int x, int y) { return x + y; });
}

// A capture that is only read, by reference or by copy, of another object.
// rules: STN-204
// expect: stone: assuming
void offset_by(std::vector<int>& v, const std::vector<int>& by, int k) {
  std::for_each(std::execution::par, v.begin(), v.end(), [&by, k](int& x) { x = x + k + (by.empty() ? 0 : by[0]); });
}

// for_each_n, a local lambda and a generic one.
// rules: STN-204
// expect: stone: assuming
void reset_first(std::vector<int>& v, int k) {
  auto set = [&k](int& x) { x = k; };
  std::for_each_n(std::execution::par, v.begin(), v.size() / 2, set);
  std::for_each(std::execution::seq, v.begin(), v.end(), [](auto& x) { x = x + 1; });
}

// Elements that own what they hold: strings, vectors, unique_ptr, map nodes.
// rules: STN-204
// expect: stone: assuming
void grow_each(std::vector<std::string>& s, std::vector<std::vector<int>>& rows,
               std::vector<std::unique_ptr<int>>& owned, std::map<int, double>& m) {
  std::for_each(std::execution::par, s.begin(), s.end(), [](std::string& e) { e += "!"; });
  std::for_each(std::execution::par, rows.begin(), rows.end(), [](std::vector<int>& r) { r.push_back(0); });
  std::for_each(std::execution::par, owned.begin(), owned.end(), [](std::unique_ptr<int>& p) {
    if (p) *p = 1;
  });
  std::for_each(std::execution::par, m.begin(), m.end(), [](std::pair<const int, double>& e) {
    e.second = std::sqrt(e.second);
  });
}

// --- rejected ---

// The calls in other threads write the same capture.
// rules: STN-204
// expect: not-stone: calls std::for_each with an execution policy and a lambda that writes 'n', captured by reference: the calls in other threads write it too (STN-204)
int count_all(std::vector<int>& v) {
  int n = 0;
  std::for_each(std::execution::par, v.begin(), v.end(), [&n](int& x) { x = 0; n = n + 1; });
  return n;
}

// The same through a function of the program, and through a local lambda.
// rules: STN-204
// expect: not-stone: calls std::for_each with an execution policy and a lambda that writes 'total', captured by reference
long sum_all(const std::vector<int>& v) {
  long total = 0;
  std::for_each(std::execution::par, v.begin(), v.end(), [&total](int x) { accumulate_into(total, x); });
  return total;
}
// rules: STN-204
// expect: not-stone: calls std::for_each with an execution policy and a lambda that writes 'last', captured by reference
int last_of(std::vector<int>& v) {
  int last = 0;
  auto keep = [&last](int& x) { last = x; };
  std::for_each(std::execution::par, v.begin(), v.end(), keep);
  return last;
}

// Another object written from every call.
// rules: STN-204
// expect: not-stone: calls std::for_each with an execution policy and a lambda that writes 'w', captured by reference
void copy_first(std::vector<int>& v, std::vector<int>& w) {
  std::for_each(std::execution::par, v.begin(), v.end(), [&w](int& x) { w[0] = x; });
}

// Elements that point to objects other elements may point to.
// rules: STN-204
// expect: not-stone: calls std::for_each with an execution policy over elements of type std::span<int>, which may reach an object that another element reaches too (STN-204)
void clear_spans(std::vector<std::span<int>>& v) {
  std::for_each(std::execution::par, v.begin(), v.end(), [](std::span<int> s) {
    if (!s.empty()) s[0] = 0;
  });
}

// std::vector<bool>: two elements may be bits of one byte.
// rules: STN-204
// expect: not-stone: calls std::transform with an execution policy over elements that are not objects of their own
void signs(const std::vector<int>& v, std::vector<bool>& positive) {
  std::transform(std::execution::par, v.begin(), v.end(), positive.begin(), [](int x) { return x > 0; });
}

// Output from several threads.
// rules: STN-204
// expect: not-stone: which runs in several threads at once and does input or output ('std::cout') (STN-204)
void print_all(const std::vector<int>& v) {
  std::for_each(std::execution::par, v.begin(), v.end(), [](int x) { std::cout << x << '\n'; });
}

// A function from the trust file may reach anything.
void touch(int& x);
// rules: STN-204
// expect: not-stone: which runs in several threads at once and has no definition in the analysed sources
void touch_all(std::vector<int>& v) {
  std::for_each(std::execution::par, v.begin(), v.end(), [](int& x) { touch(x); });
}

// A function object other than a lambda, and a std::function.
struct Twice {
  // rules: STN-204
  // expect: stone
  int operator()(int x) const { return 2 * x; }
};
// rules: STN-204
// expect: not-stone: calls std::transform with an execution policy and a function object: only a lambda or the name of a function (STN-204)
void twice_all(const std::vector<int>& v, std::vector<int>& out) {
  std::transform(std::execution::par, v.begin(), v.end(), out.begin(), Twice{});
}

// The output range shifted into the input range: as without the policy.
// rules: STN-204
// expect: not-stone: loans: iterator arguments 2 and 4 of 'std::transform' may point into the same object
void shift_up(std::vector<int>& v) {
  std::transform(std::execution::par, v.begin(), v.end() - 1, v.begin() + 1, [](int x) { return x + 1; });
}

// Algorithms other than these three keep STN-79.
// rules: STN-79
// expect: not-stone: lambda argument of 'std::sort', which may call it after it returns or in another thread (STN-79)
void sort_down(std::vector<int>& v) {
  std::sort(std::execution::par, v.begin(), v.end(), [](int a, int b) { return a > b; });
}

// An overload with a policy has its iterators one position later: the roles
// of the line for the overload without it do not apply. std::count has a
// line of its own for the policy form, whose range is checked; std::sort
// has none, so its roles are unknown (under seq; another policy is refused
// before, STN-204).
// rules: STN-77
// expect: not-stone: loans: the range (first, last) of 'std::count' is 'a[*]' to 'b[*]', which are not known to be the same object
long count_across(std::vector<int>& a, std::vector<int>& b) {
  return std::count(std::execution::par, a.begin(), b.end(), 0);
}

// rules: STN-77
// expect: not-stone: loans: the iterator arguments of 'std::sort' have no roles in summaries/std.txt
void sort_across(std::vector<int>& a, std::vector<int>& b) {
  std::sort(std::execution::seq, a.begin(), b.end());
}
