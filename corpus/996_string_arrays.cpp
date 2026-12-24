// STN-75: a built-in array of a value type with code of its own
// (std::string, std::vector) is an owned array, as a std::array is: the
// elements are followed as w[*] and what they own as w[*][*].
// std-trust: builtin

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

// rules: STN-75
// expect: stone: assuming
std::size_t lookup(unsigned i) {
  const std::string months[3] = {"jan", "feb", "mar"};
  return months[i % 3].size();
}

// rules: STN-75
// expect: stone: assuming
std::size_t total() {
  const std::string words[3] = {"a", "bb", "ccc"};
  std::size_t n = 0;
  for (const auto& w : words) n += w.size();
  return n;
}

// rules: STN-75
// expect: stone: assuming
void grow(std::string& s) { s += "x"; }

// rules: STN-75
// expect: stone: assuming
std::size_t write_one() {
  std::string w[2] = {"a", "b"};
  grow(w[1]);
  return w[0].size() + w[1].size();
}

struct Table {
  std::string rows[2];
};
// rules: STN-75
// expect: stone: assuming
std::size_t rows_of(const Table& t) { return t.rows[0].size() + t.rows[1].size(); }

// rules: STN-75
// expect: stone: assuming
std::size_t vectors() {
  std::vector<int> v[2];
  v[0].push_back(1);
  return v[0].size() + v[1].size();
}

// A view into an element ends when the array changes.
// rules: STN-75
// expect: not-stone: loans: changes 'w[*]' while 'sv' borrows 'w[*][*]' and is used later
std::size_t view_then_change() {
  std::string w[2] = {"abc", "d"};
  std::string_view sv = w[0];
  w[0] = "a much longer text than before";
  return sv.size();
}

// rules: STN-75
// expect: not-stone: loans: changes 'w[*]' while 'c' borrows 'w[*][*]' and is used later
char reference_then_append() {
  std::string w[2] = {"abc", "d"};
  const char& c = w[0][0];
  w[0] += "more text that may reallocate";
  return c;
}

// rules: STN-75
// expect: not-stone: loans: returns a loan of 'w[*][*]', which does not outlive the function
std::string_view escapes() {
  std::string w[1] = {"abc"};
  return w[0];
}

// rules: STN-75
// expect: stone: assuming
void append(std::string& a, const std::string& b) { a += b; }

// rules: STN-75
// expect: not-stone: loans: operands 'w[*]' and 'w[*]' of the call to 'append' may be the same object
void same_element(unsigned i, unsigned j) {
  std::string w[2] = {"a", "b"};
  append(w[i % 2], w[j % 2]);
}

// A parameter written as an array is a pointer.
// rules: STN-75
// expect: not-stone: unsupported expression: ArraySubscriptExpr on a pointer
std::size_t pointer_parameter(const std::string names[3]) { return names[0].size(); }
