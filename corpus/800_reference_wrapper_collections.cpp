// STN-224: std::reference_wrapper is a loan value, like a pointer that is
// never null and is rebound by assignment. std::ref and std::cref borrow
// their argument; get() and the conversion to T& reach it. A std::vector
// or std::array of wrappers holds those loans.
// std-trust: builtin
#include <algorithm>
#include <array>
#include <execution>
#include <functional>
#include <vector>

// rules: STN-224
// expect: stone: assuming std::cref
int sum_vector(const int& x, const int& y) {
  std::vector<std::reference_wrapper<const int>> v;
  v.push_back(std::cref(x));
  v.push_back(std::cref(y));
  return v[0].get() + v[1].get();
}

// rules: STN-224
// expect: stone: assuming std::array::operator[], std::cref
int sum_array(const int& x, const int& y) {
  std::array<std::reference_wrapper<const int>, 2> a{std::cref(x), std::cref(y)};
  return a[0].get() + a[1].get();
}

// Two std::ref calls in one list are no side effect: each only takes an
// address.
// rules: STN-224
// expect: stone: assuming std::ref
void bump_both(int& x, int& y) {
  std::array<std::reference_wrapper<int>, 2> a{std::ref(x), std::ref(y)};
  for (int& e : a) ++e;
}

// bump_both changes both: the same object twice is the aliasing rule's.
// rules: STN-224, STN-53
// expect: not-stone: loans: operands 'a' and 'a' of the call to 'bump_both' may be the same object and one is changed
int bump_same(int& a) {
  bump_both(a, a);
  return a;
}

// rules: STN-224, STN-10
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
std::vector<std::reference_wrapper<const int>> dangling_local() {
  int z = 1;
  std::vector<std::reference_wrapper<const int>> v;
  v.push_back(std::cref(z));
  return v;
}

// rules: STN-224
// expect: not-stone: loans: changes 'src' while 'v' borrows 'src[*]' and is used later
int grows(std::vector<int>& src) {
  std::vector<std::reference_wrapper<int>> v;
  v.push_back(std::ref(src[0]));
  src.push_back(1);
  return v[0].get();
}

// Assignment rebinds the wrapper: the loan follows.
// rules: STN-224, STN-10
// expect: not-stone: loans: returns a loan of 'z', which does not outlive the function
std::reference_wrapper<const int> rebound_to_local(const int& x) {
  int z = 1;
  std::reference_wrapper<const int> r = std::cref(x);
  r = std::cref(z);
  return r;
}

// rules: STN-224, STN-10
// expect: stone: assuming std::cref
std::reference_wrapper<const int> rebound_to_parameter(const int& x, const int& y) {
  std::reference_wrapper<const int> r = std::cref(x);
  r = std::cref(y);
  return r;
}

// rules: STN-53
// expect: stone
void write_both(int& a, int& b) {
  a = 1;
  b = 2;
}

// Two writable wrappers of one object to a call that writes through both.
// rules: STN-224, STN-53
// expect: not-stone: loans: operands 'x[*]' and 'x[*]' of the call to 'write_both' may be the same object and one is changed
int alias_through_get(int& x) {
  std::reference_wrapper<int> r = std::ref(x);
  std::reference_wrapper<int> s = std::ref(x);
  write_both(r.get(), s.get());
  return x;
}

// A wrapper of the vector itself, not of an element, stays valid when the
// vector grows ([vector.modifiers]: only references to elements may end).
// rules: STN-224
// expect: stone: assuming std::cref
int changed_while_held(std::vector<int>& x) {
  std::reference_wrapper<const std::vector<int>> r = std::cref(x);
  x.push_back(1);
  return static_cast<int>(r.get().size());
}

// Wrappers to one object in several threads at once.
// rules: STN-224, STN-204
// expect: not-stone: calls std::for_each with an execution policy over elements of type std::reference_wrapper<int>, which may reach an object that another element reaches too
int parallel_bump(int& x) {
  std::vector<std::reference_wrapper<int>> v;
  v.push_back(std::ref(x));
  v.push_back(std::ref(x));
  std::for_each(std::execution::par, v.begin(), v.end(), [](std::reference_wrapper<int> r) { ++r.get(); });
  return x;
}
