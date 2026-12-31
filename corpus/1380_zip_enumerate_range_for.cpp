// std-trust: builtin
// STN-35: a range-for over std::views::zip(r1, ..., rn) or
// std::views::enumerate(r) of named const std sequence containers. The
// element is a tuple of an index and const references, so the loop only
// reads; the loop variable is a structured binding.
#include <list>
#include <ranges>
#include <string>
#include <vector>

// rules: STN-35
// expect: stone: assuming
long weighted(const std::vector<int>& v) {
  long s = 0;
  for (auto [i, x] : std::views::enumerate(v)) s += i * x;
  return s;
}

// rules: STN-35
// expect: stone: assuming
long weighted_piped(const std::vector<int>& v) {
  long s = 0;
  for (const auto& [i, x] : v | std::views::enumerate) s += i + x;
  return s;
}

// rules: STN-35
// expect: stone: assuming
int dot(const std::vector<int>& a, const std::vector<int>& b) {
  int s = 0;
  for (auto [x, y] : std::views::zip(a, b)) s += x * y;
  return s;
}

// rules: STN-35
// expect: stone: assuming
int mixed(const std::vector<int>& a, const std::string& b, const std::list<int>& c) {
  int s = 0;
  for (const auto& [x, y, z] : std::views::zip(a, b, c)) s += x + y + z;
  return s;
}

// --- Rejected ---

// A non-const range gives references that can write.
// rules: STN-35
// expect: not-stone: range-for over views::zip of a non-const range
int writable(std::vector<int>& a, const std::vector<int>& b) {
  int s = 0;
  for (auto [x, y] : std::views::zip(a, b)) s += x * y;
  return s;
}

std::vector<int> fresh();

// A temporary range.
// rules: STN-35
// expect: not-stone: range-for over views::zip of std::vector<int>
int over_temporary() {
  int s = 0;
  for (auto [x] : std::views::zip(fresh())) s += x;
  return s;
}

// The tuple itself as the loop variable.
// rules: STN-35
// expect: not-stone: range-for over views::zip requires a structured binding
int whole_tuple(const std::vector<int>& a) {
  int s = 0;
  for (auto t : std::views::zip(a, a)) s += std::get<0>(t);
  return s;
}

std::vector<int> shared{1, 2};

// A global range.
// rules: STN-35
// expect: not-stone: range-for over views::enumerate of std::vector<int>
long over_global() {
  long s = 0;
  for (auto [i, x] : std::views::enumerate(shared)) s += x;
  return s;
}
