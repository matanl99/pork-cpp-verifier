// P-7 (STN-37): en const-referens bunden till ett avrefererat iteratoranrop
// (`*c.begin()`, `c.find(k)->second`) läser bara, som `int e = *c.begin();`.
// begin och find har access i summaries/std.txt: de ändrar inte c. Att
// referensen förblir giltig avgör lånemodellen.

#include <map>
#include <string>
#include <vector>

// rules: STN-37
// expect: stone: assuming
int first(std::vector<int>& c) {
  const auto& e = *c.begin();
  return e;
}

// rules: STN-37
// expect: stone: assuming
int found(std::map<int, int>& c) {
  const auto& e = c.find(1)->second;
  return e;
}

// rules: STN-37
// expect: stone: assuming
std::size_t name_size(std::map<int, std::string>& c) {
  const std::string& name = c.find(1)->second;
  return name.size();
}

// Referensen lever när c ändras.
// rules: STN-37
// expect: not-stone: loans: changes 'c' while 'e' borrows 'c[*]' and is used later
int dangling(std::vector<int>& c) {
  const auto& e = *c.begin();
  c.push_back(1);
  return e;
}

// rules: STN-37
// expect: not-stone: loans: changes 'c' while 'e' borrows 'c[*].second' and is used later
int erased(std::map<int, int>& c) {
  const auto& e = c.find(1)->second;
  c.erase(1);
  return e;
}

// Värdet är läst innan c ändras.
// rules: STN-37
// expect: stone: assuming
int read_before(std::vector<int>& c) {
  const auto& e = *c.begin();
  int x = e;
  c.push_back(1);
  return x;
}

// Att skriva genom iteratorn underkänns fortfarande.
// rules: STN-37
// expect: not-stone: side effect inside expression: call to 'std::vector<int>::begin' modifies its arguments
int written(std::vector<int>& c) {
  auto& e = *c.begin();
  e = 2;
  return e;
}
