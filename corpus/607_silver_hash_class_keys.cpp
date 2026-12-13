// pork-args: --silver
// std-trust: builtin
//
// SLV-139: a call of std's std::hash<T>::operator() for a scalar or a
// string is the evaluation of its argument and an unknown size_t. An
// unordered container whose key is a class of the program, compared by its
// operator== and hashed by the program's std::hash specialization, is
// modelled as with a string key; each lookup also calls the program's hash
// on the key, so what the hash may do wrong is found where the container
// is used.

#include <cstddef>
#include <functional>
#include <string>
#include <unordered_map>
#include <unordered_set>

// rules: SLV-139
// expect: silver: assuming
std::size_t hash_number(int v) { return std::hash<int>{}(v); }

// rules: SLV-139
// expect: silver: assuming
std::size_t hash_text(const std::string& s) { return std::hash<std::string>{}(s); }

// The argument is still evaluated.
// rules: SLV-139
// expect: stone: not silver: arithmetic overflow on signed * in v * 1000
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
std::size_t hash_scaled(int v) { return std::hash<int>{}(v * 1000); }

struct Host {
  std::string name;
  // rules: SLV-139
  // expect: silver: assuming
  bool operator==(const Host&) const = default;
};
template <>
struct std::hash<Host> {
  // rules: SLV-139
  // expect: silver: assuming
  std::size_t operator()(const Host& h) const noexcept { return std::hash<std::string>{}(h.name); }
};

// rules: SLV-139
// expect: silver: assuming
int port_of(const std::unordered_map<Host, int>& ports, const Host& h) {
  auto it = ports.find(h);
  return it == ports.end() ? -1 : it->second;
}

struct Slot {
  int index;
  // rules: SLV-139
  // expect: silver
  bool operator==(const Slot& o) const { return index == o.index; }
};
template <>
struct std::hash<Slot> {
  // rules: SLV-139
  // expect: silver
  std::size_t operator()(const Slot& s) const noexcept { return static_cast<std::size_t>(s.index); }
};

// rules: SLV-139
// expect: silver: assuming
bool add_slot(std::unordered_set<Slot>& slots, Slot s) { return slots.insert(s).second; }

struct Cell {
  int row;
  // rules: SLV-139
  // expect: silver
  bool operator==(const Cell&) const = default;
};
template <>
struct std::hash<Cell> {
  // rules: SLV-139
  // expect: stone: not silver: arithmetic overflow on signed * in c.row * 31
  // expect[esbmc]: stone: not silver: arithmetic overflow on signed *
  std::size_t operator()(const Cell& c) const noexcept { return static_cast<std::size_t>(c.row * 31); }
};

// The lookup runs the program's hash: its overflow is this function's.
// rules: SLV-139
// expect: stone: not silver: arithmetic overflow on signed * in c.row * 31
// expect[esbmc]: stone: not silver: arithmetic overflow on signed *
bool has_cell(const std::unordered_set<Cell>& cells, Cell c) { return cells.contains(c); }
