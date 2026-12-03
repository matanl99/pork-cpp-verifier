// STN-151 med C++20: __range förlänger bara den yttersta temporären. Det
// som lånar en temporär inuti intervallet dinglar (P2718 gäller först i C++23).
// std: c++20
#include <string>
#include <string_view>
#include <vector>

// rules: STN-151
// expect: stone: assuming
std::vector<int> numbers() { return {1, 2, 3}; }

// rules: STN-151
// expect: stone: assuming
std::string make_string() { return "a string long enough for the heap allocation"; }

// rules: STN-151
// expect: stone: assuming
const std::string& pick(const std::string& a, const std::string& b) { return a.size() > b.size() ? a : b; }

// rules: STN-151
// expect: stone: assuming
int range_temp() {
  int n = 0;
  for (const int x : numbers()) n += x;
  return n;
}

// rules: STN-151
// expect: not-stone: loans: the range-for iterator borrows a temporary that is destroyed at the end of the full-expression: 'std::string("short")'
int range_pick_temps() {
  int n = 0;
  for (const char c : pick(std::string("short"), std::string("a much longer string than the other"))) n += c;
  return n;
}

// rules: STN-151
// expect: not-stone: loans: the range-for iterator borrows a temporary that is destroyed at the end of the full-expression: 'make_string()'
int range_view_of_temp() {
  int n = 0;
  for (char c : std::string_view(make_string())) n += c;
  return n;
}
