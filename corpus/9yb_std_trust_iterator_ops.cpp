// next, prev, advance, size, ssize and empty are in the built-in std trust
// (STN-4). std.txt: next(i, n) and prev(i, n) are positions in what i points
// into and borrow nothing else; size, ssize and empty only read.
// std-trust: builtin
#include <iterator>
#include <string>
#include <vector>

// rules: STN-4, STN-62
// expect: stone: assuming std::next, std::size
int second_plus_size(const std::vector<int>& v) { return *std::next(v.begin()) + static_cast<int>(std::size(v)); }

// rules: STN-4
// expect: stone: assuming std::empty, std::ssize
bool short_or_empty(const std::string& s) { return std::empty(s) || std::ssize(s) > 3; }

// rules: STN-4
// expect: stone: assuming std::size
int array_size(int (&a)[4]) { return static_cast<int>(std::size(a)); }

// rules: STN-4, STN-62
// expect: stone: assuming std::advance, std::prev
int step(const std::vector<int>& v) {
  auto it = v.begin();
  std::advance(it, 1);
  return *it + *std::prev(v.end());
}

// The result of next borrows only a: clearing b leaves it valid.
// rules: STN-62
// expect: stone: assuming std::next
int other_vector(std::vector<int>& a, std::vector<int>& b) {
  auto it = std::next(a.begin());
  b.clear();
  return *it;
}

// The result of next borrows v; push_back may reallocate.
// rules: STN-62
// expect: not-stone: loans: changes 'v' while 'it' borrows 'v[*]' and is used later
int next_after_push(std::vector<int>& v) {
  auto it = std::next(v.begin());
  v.push_back(1);
  return *it;
}
