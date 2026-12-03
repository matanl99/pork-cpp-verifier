// STN-151: range-for över en temporär. __range förlänger temporären (ett
// värde, eller ett fält i ett) till loopens slut; C++23 förlänger också
// temporärer inuti intervallet (P2718). Om något dinglar avgör lånemodellen,
// som ser vilka temporärer clang förlänger. Med C++20: korpus 274.
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct Config {
  std::vector<std::string> keys;
  std::string name;
};

// rules: STN-151
// expect: stone: assuming
Config load() { return Config{{"alpha-key-long-enough-for-heap", "beta"}, "config-name-long-enough-for-heap"}; }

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
std::map<int, int> table(int k) {
  std::map<int, int> m;
  m[k] = k + 1;
  return m;
}

// --- godtas ------------------------------------------------------------------

// rules: STN-151
// expect: stone: assuming
int range_temp() {
  int n = 0;
  for (const int x : numbers()) n += x;
  return n;
}

// rules: STN-151
// expect: stone: assuming
int range_member_of_temp() {
  int n = 0;
  for (const std::string& k : load().keys) n += static_cast<int>(k.size());
  return n;
}

// rules: STN-151
// expect: stone: assuming
int range_list() {
  int n = 0;
  for (int x : std::vector<int>{1, 2}) n += x;
  return n;
}

// rules: STN-151
// expect: stone: assuming
int range_write_temp() {
  int n = 0;
  for (int& x : numbers()) {
    x += 1;
    n += x;
  }
  return n;
}

// rules: STN-151
// expect: stone: assuming
int range_map_temp(int k) {
  int n = 0;
  for (const auto& [key, value] : table(k)) n += key + value;
  return n;
}

// P2718: temporärerna i pick(...) lever loopen ut.
// rules: STN-151
// expect: stone: assuming
int range_pick_temps() {
  int n = 0;
  for (const char c : pick(std::string("short"), std::string("a much longer string than the other"))) n += c;
  return n;
}

// __begin och __end kommer från samma __range, också när det kan vara a eller b.
// rules: STN-151, STN-136
// expect: stone: assuming
int range_pick_lvalues(const std::string& a, const std::string& b) {
  int n = 0;
  for (const char c : pick(a, b)) n += c;
  return n;
}

// --- avvisas -----------------------------------------------------------------

// Sunt med P2718, men lånemodellen följer inte en förlängd vy över en
// förlängd sträng.
// rules: STN-151
// expect: not-stone: loans: cannot follow the loans of a stored loan-bearing value
int range_view_of_temp() {
  int n = 0;
  for (char c : std::string_view(make_string())) n += c;
  return n;
}

// Ingen range-for: elementet i en temporär dör med satsen.
// rules: STN-151
// expect: not-stone: loans:
int elem_of_temp() {
  const int& x = numbers()[0];
  return x;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"load", [] { return load().keys.size() == 2 ? 0 : 1; }},
    {"numbers", [] { return numbers().size() == 3 ? 0 : 1; }},
    {"make_string", [] { return make_string().empty() ? 1 : 0; }},
    {"pick", [] { std::string a = "a", b = "bb"; return pick(a, b) == "bb" ? 0 : 1; }},
    {"table", [] { return table(1).at(1) == 2 ? 0 : 1; }},
    {"range_temp", [] { return range_temp() == 6 ? 0 : 1; }},
    {"range_member_of_temp", [] { return range_member_of_temp() > 0 ? 0 : 1; }},
    {"range_list", [] { return range_list() == 3 ? 0 : 1; }},
    {"range_write_temp", [] { return range_write_temp() == 9 ? 0 : 1; }},
    {"range_map_temp", [] { return range_map_temp(1) == 3 ? 0 : 1; }},
    {"range_pick_temps", [] { return range_pick_temps() > 0 ? 0 : 1; }},
    {"range_pick_lvalues", [] { return range_pick_lvalues("ab", "c") == 'a' + 'b' ? 0 : 1; }})
#endif
