// pork-args: --silver
//
// SLV-234: a range-for over a class whose begin() and end() return the
// begin and end of the same field goes over that field.

// std-trust: builtin
#include <array>
#include <vector>

// begin() and end() return a container iterator, which is not translated:
// they are not silver, and nothing but a range-for may call them (STN-222).
struct Bag {
  std::vector<int> items;
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto begin() const { return items.begin(); }
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto end() const { return items.end(); }
};

struct Row {
  std::array<int, 4> cells;
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto begin() { return cells.begin(); }
  // rules: SLV-234
  // expect: stone: not silver (not supported yet): Silver does not handle
  auto end() { return cells.end(); }
};

// rules: SLV-234
// expect: silver: std::vector size <= 16
long halves(const Bag& b) {
  long total = 0;
  for (int x : b) total += x / 2;
  return total;
}

// The sum of any int values may overflow.
// rules: SLV-234
// expect: stone: not silver (error): arithmetic overflow on signed +
int sum(const Bag& b) {
  int total = 0;
  for (int x : b) total += x;
  return total;
}

// rules: SLV-234
// expect: stone: not silver (error): division by zero
int shares(const Bag& b) {
  int total = 0;
  for (int x : b)
    if (total < 1000) total += 100 / x;
  return total;
}

// Writes through the loop variable change the field.
// rules: SLV-234
// expect: silver: assuming
void step(Row& r) {
  for (int& x : r)
    if (x < 1000) x += 1;
}
