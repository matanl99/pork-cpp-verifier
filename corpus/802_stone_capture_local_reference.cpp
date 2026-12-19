// STN-146, STN-62: a lambda that captures a local reference by reference
// borrows what the reference refers to. The loan model rejects a change of
// it while the lambda is used later; nothing else the lambda captures by
// reference may hold that place.
// std-trust: builtin

#include <algorithm>
#include <iterator>
#include <string>
#include <vector>

// ---- allowed

// Called before the vector grows.
// rules: STN-146, STN-62
// expect: stone: assuming
int doubled_then_grown(std::vector<int>& v) {
  int& r = v[0];
  auto f = [&r] { return r * 2; };
  int x = f();
  v.push_back(x);
  return x;
}
// rules: STN-146, STN-62
// expect: stone: assuming
int read_element(const std::vector<int>& v) {
  const int& r = v[0];
  auto f = [&r] { return r + 1; };
  return f();
}
// A write through the reference is a write to the element.
// rules: STN-146, STN-62
// expect: stone: assuming
int write_element(std::vector<int>& v) {
  int& r = v[0];
  auto f = [&r] { r = 5; };
  f();
  return v[0];
}
// rules: STN-146
// expect: stone
int bump_local(int a) {
  int& r = a;
  auto f = [&r] { ++r; };
  f();
  return a;
}
// A reference into another vector than the one the lambda changes.
// rules: STN-146, STN-62
// expect: stone: assuming
int grow_other(std::vector<int>& v, std::vector<int>& u) {
  int& r = v[0];
  std::vector<int>& w = u;
  auto f = [&r, &w] {
    w.push_back(1);
    return r;
  };
  return f();
}
// rules: STN-146, STN-62
// expect: stone: assuming
int add_to_each(std::vector<int>& v, const std::vector<int>& u) {
  const int& r = u[0];
  std::for_each(v.begin(), v.end(), [&r](int& e) { e += r; });
  return v[0];
}

// ---- rejected

// rules: STN-146, STN-62
// expect: not-stone: loans: changes 'v' while 'f' borrows 'v[*]' and is used later
int grown_then_called(std::vector<int>& v) {
  int& r = v[0];
  auto f = [&r] { return r; };
  v.push_back(1);
  return f();
}
// rules: STN-146, STN-62
// expect: not-stone: loans: changes 's' while 'f' borrows 's[*]' and is used later
int cleared_then_called(std::string& s) {
  char& c = s[0];
  auto f = [&c] { return c; };
  s.clear();
  return f();
}
// A reference to a reference: the same element.
// rules: STN-146, STN-62
// expect: not-stone: loans: changes 'v' while 'f' borrows 'v[*]' and is used later
int through_second_reference(std::vector<int>& v) {
  int& r = v[0];
  int& q = r;
  auto f = [&q] { return q; };
  v.push_back(1);
  return f();
}
// The body grows v and reads r: r may dangle there.
// rules: STN-146
// expect: not-stone: lambda captures local reference 'r' and 'v' by reference, which may hold what 'r' refers to
int grows_inside(std::vector<int>& v) {
  int& r = v[0];
  auto f = [&] {
    v.push_back(1);
    return r;
  };
  return f();
}
// rules: STN-146
// expect: not-stone: lambda captures local reference 'r' and 'w' by reference, which may hold what 'r' refers to
int grows_through_alias(std::vector<int>& v) {
  int& r = v[0];
  std::vector<int>& w = v;
  auto f = [&r, &w] {
    w.push_back(1);
    return r;
  };
  return f();
}
// The element is also an argument the lambda writes.
// rules: STN-146, STN-62
// expect: not-stone: loans: operand 'v[*]' of the call
int element_as_argument(std::vector<int>& v) {
  int& r = v[0];
  auto f = [&r](int& y) {
    r = y;
    y = 1;
  };
  f(v[0]);
  return v[0];
}
// The algorithm grows v while the lambda reads r.
// rules: STN-146, STN-62
// expect: not-stone: loans: operands 'v' and 'v[*]' of the call to 'std::generate_n' may be the same object
int generated_into_same(std::vector<int>& v) {
  int& r = v[0];
  std::generate_n(std::back_inserter(v), 3, [&r] { return r; });
  return v[1];
}
