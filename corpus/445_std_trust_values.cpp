// make_pair, make_tuple, gcd, lcm and the sto* conversions are in the built-in
// std trust (STN-4). The loan model keeps what the arguments borrow in the
// result (the cautious default for make_pair).
// std-trust: builtin
#include <functional>
#include <numeric>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

// rules: STN-4
// expect: stone: assuming std::make_pair
std::pair<int, int> neighbours(int a) { return std::make_pair(a, a + 1); }

// rules: STN-4
// expect: stone: assuming std::make_tuple
std::tuple<int, double, std::string> record(int a, const std::string& s) { return std::make_tuple(a, 1.0, s); }

// An unrepresentable result is undefined like signed overflow: Silver's.
// rules: STN-4
// expect: stone: assuming std::gcd, std::lcm
int divisors(int a, int b) { return std::gcd(a, b) + std::lcm(a, b); }

// midpoint does not overflow ([numeric.ops.midpoint]).
// rules: STN-4
// expect: stone: assuming std::midpoint
int middle(int a, int b) { return std::midpoint(a, b); }

// rules: STN-4
// expect: stone: assuming std::stod, std::stoi
int parse(const std::string& s) { return std::stoi(s) + static_cast<int>(std::stod(s)); }

// stoi writes the position through the pointer to a local (STN-17: n is
// assigned before). The call is a statement of its own: next to a read of
// n the order of the two is not fixed.
// rules: STN-4, STN-17
// expect: stone: assuming std::stoi
int parse_with_position(const std::string& s) {
  std::size_t n = 0;
  const int value = std::stoi(s, &n);
  return value + static_cast<int>(n);
}

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'std::stoi' modifies its arguments
int parse_and_read_position(const std::string& s) {
  std::size_t n = 0;
  return std::stoi(s, &n) + static_cast<int>(n);
}

// The size is a value: changing v afterwards leaves p alone.
// rules: STN-4, STN-62
// expect: stone: assuming std::make_pair
int size_pair(std::vector<int>& v, int x) {
  auto p = std::make_pair(v.size(), x);
  v.push_back(2);
  return static_cast<int>(p.first) + p.second;
}

// The pair holds an iterator into v; push_back may reallocate.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'p' borrows 'v[*]' and is used later
int iterator_pair(std::vector<int>& v, int x) {
  auto it = v.begin();
  auto p = std::make_pair(it, x);
  v.push_back(2);
  return *p.first;
}

// std::ref gives a pair with a reference element: not a value type.
// rules: STN-4
// expect: not-stone: is not a value type
int reference_pair(int& x) {
  auto p = std::make_pair(std::ref(x), 1);
  return p.first;
}
