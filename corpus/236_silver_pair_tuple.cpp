// pork-args: --silver
//
// SLV-56: std::pair och std::tuple som C-structar, std::get, jämförelser och
// structured bindings. Funktionerna ger 1 om modellen stämmer och delar annars
// med noll.

#include <string>
#include <tuple>
#include <utility>

// rules: SLV-56
// expect: silver: assuming
int half_first(const std::pair<int, int>& p) { return p.first / 2; }

// rules: SLV-56
// expect: silver: assuming
std::pair<int, int> made(int a) { return std::make_pair(a % 5, 7); }

// rules: SLV-56
// expect: silver: assuming
int made_second(int a) { return 10 / made(a).second; }

// rules: SLV-56
// expect: stone: not silver: division by zero
int bad_first(std::pair<int, int> p) { return 10 / p.first; }

// rules: SLV-56
// expect: silver: assuming
int get_by_type(std::tuple<int, char, long> t) {
  std::get<char>(t) = 'q';
  return 10 / (std::get<1>(t) - 'p');
}

// rules: SLV-56
// expect: silver: assuming
int defaults() {
  std::pair<int, double> p;
  std::tuple<int, int> t;
  return 10 / (p.first + std::get<1>(t) + 1);
}

// rules: SLV-56
// expect: silver: assuming
int nested_order(std::pair<int, std::pair<int, int>> a) {
  if (a.second.second > 1000) return 1;
  auto b = a;
  b.second.second = a.second.second + 1;
  int z = 0;
  return a < b && !(b < a) && a != b ? 1 : 10 / z;
}

// Första elementet avgör, även när det andra pekar åt andra hållet.
// rules: SLV-56
// expect: silver: assuming
int first_decides(std::pair<int, int> a) {
  if (a.first > 1000 || a.second < -1000) return 1;
  std::pair<int, int> b{a.first + 1, a.second - 1};
  int z = 0;
  return a < b ? 1 : 10 / z;
}

// rules: SLV-56
// expect: silver: assuming
int equal_strings(const std::pair<std::string, int>& a) {
  auto b = a;
  int z = 0;
  return a == b ? 1 : 10 / z;
}

// rules: SLV-56, STN-84
// expect: silver: assuming
int binding_copy(std::pair<int, int>& p) {
  if (p.first != 5) return 1;
  auto [a, b] = p;
  a = 0;
  return 10 / p.first + b % 2;
}

// rules: SLV-56, STN-84
// expect: stone: not silver: division by zero
int binding_reference(std::pair<int, int>& p) {
  auto& [a, b] = p;
  a = 0;
  return 10 / p.first + b % 2;
}

// rules: SLV-56, STN-84
// expect: silver: assuming
int binding_tuple(std::tuple<int, int> t) {
  auto [x, y] = t;
  return x % 10 + y % 10;
}

struct Point {
  int x;
  int y;
};

// rules: SLV-56, STN-84
// expect: silver
int binding_struct(Point& p) {
  auto& [a, b] = p;
  b = 2;
  return 10 / p.y + a % 2;
}

// rules: SLV-56
// expect: stone: not silver: cannot translate to C: ordering of double
bool order_double(std::pair<double, int> a, std::pair<double, int> b) { return a < b; }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"half_first", [] { return half_first({4, 1}) == 2 ? 0 : 1; }},
    {"made", [] { return made(6) == std::pair<int, int>{1, 7} ? 0 : 1; }},
    {"made_second", [] { return made_second(1) == 1 ? 0 : 1; }},
    {"bad_first", [] { return bad_first({0, 1}); }},
    {"get_by_type", [] { return get_by_type({1, 'a', 2}) == 10 ? 0 : 1; }},
    {"defaults", [] { return defaults() == 10 ? 0 : 1; }},
    {"nested_order", [] { return nested_order({1, {2, 3}}) == 1 ? 0 : 1; }},
    {"first_decides", [] { return first_decides({1, 5}) == 1 ? 0 : 1; }},
    {"equal_strings", [] { return equal_strings({"ab", 1}) == 1 ? 0 : 1; }},
    {"binding_copy", [] { std::pair<int, int> p{5, 1}; return binding_copy(p) == 3 ? 0 : 1; }},
    {"binding_reference", [] { std::pair<int, int> p{5, 1}; return binding_reference(p); }},
    {"binding_tuple", [] { return binding_tuple({1, 2}) == 3 ? 0 : 1; }},
    {"binding_struct", [] { Point p{1, 0}; return binding_struct(p) == 6 ? 0 : 1; }},
    {"order_double", [] { return order_double({1.0, 1}, {2.0, 1}) ? 0 : 1; }})
#endif
