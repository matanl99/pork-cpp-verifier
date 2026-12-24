// pork-args: --silver
// std-trust: builtin
#include <array>
#include <string_view>

struct Entry {
  std::string_view key;
  int value = 0;
};

constexpr std::array<Entry, 2> entries = {{{"amp", 1}, {"lt", 2}}};

// rules: SLV-45, SLV-44
// expect: silver: assuming
char lookup(bool first) {
  const Entry& entry = entries[first ? 0 : 1];
  return entry.key[1];
}

// rules: SLV-45, SLV-44
// expect: stone: not silver: precondition of 'std::string_view::operator[]'
char short_key() { return entries[1].key[2]; }

// rules: SLV-45
// expect: silver: assuming
int initially_empty() {
  Entry e;
  // analyzer: core.DivideZero: a default-constructed std::string_view is empty, so the divisor is 1
  return 1 / (e.key.empty() ? 1 : 0);
}
