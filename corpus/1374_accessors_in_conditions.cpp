// std-trust: builtin
// STN-20, STN-21: in the condition of an assert (and of an assumption) a
// std accessor whose result is only read (begin, end, data, front, ...
// handed to a std function that only reads, or compared) changes nothing,
// also on a non-const object, as it does in a statement.
// lexicographical_compare and includes only read both ranges.
#include <algorithm>
#include <cassert>
#include <iterator>
#include <map>
#include <numeric>
#include <random>
#include <ranges>
#include <vector>

// rules: STN-20, STN-21
// expect: stone: assuming
void distance_in_assert() {
  std::vector<int> v{7, 2, 9};
  assert(std::ranges::distance(v.begin(), v.end()) > 2);
}

// rules: STN-20, STN-21
// expect: stone: assuming
void sums_in_assert(std::vector<int>& v) {
  auto m = v.begin() + 1;
  assert(std::accumulate(v.begin(), m, 0) <= std::accumulate(v.begin(), v.end(), 0) + 100);
}

// rules: STN-20, STN-21
// expect: stone: assuming
void next_in_assert(std::vector<int>& v) { assert(std::next(v.begin()) != v.end()); }

// rules: STN-20, STN-21
// expect: stone: assuming
void ranges_end_in_assert(std::vector<int>& v) { assert(std::ranges::begin(v) != std::ranges::end(v)); }

// rules: STN-20, STN-21
// expect: stone: assuming
bool not_less(std::vector<char>& a, std::vector<char>& b) {
  return !std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());
}

// rules: STN-20, STN-21
// expect: stone: assuming
int count_until_less(std::vector<char>& a, std::vector<char>& b) {
  int n = 0;
  for (; !std::lexicographical_compare(a.begin(), a.end(), b.begin(), b.end());) {
    if (a.empty()) break;
    a.pop_back();
    ++n;
  }
  return n;
}

// rules: STN-20, STN-21
// expect: stone: assuming
bool subset(std::vector<int>& a, std::vector<int>& b) { return !std::includes(a.begin(), a.end(), b.begin(), b.end()); }

// --- Rejected ---

// std::remove writes the range.
// rules: STN-20
// expect: not-stone: side effect inside expression: call to
void remove_in_assert(std::vector<int>& v) { assert(std::remove(v.begin(), v.end(), 3) != v.end()); }

// map::operator[] inserts.
// rules: STN-20
// expect: not-stone: side effect inside expression: call to 'std::map<int, int>::operator[]' modifies its arguments
void map_index_in_assert(std::map<int, int>& m) { assert(m[1] == 1); }

// A draw changes the engine.
// rules: STN-20
// expect: not-stone: side effect inside expression: call to
void draw_in_assert(std::mt19937& g) { assert(g() > 0); }

// ++ on an iterator changes it.
// rules: STN-20
// expect: not-stone: side effect inside expression: call to
void step_in_assert(std::vector<int>& v) {
  auto it = v.begin();
  assert(++it != v.end());
}

// A predicate that takes the element by non-const reference may write it.
// rules: STN-189
// expect: not-stone: calls std::count_if with
void writing_predicate_in_assert(std::vector<int>& v) {
  assert(std::count_if(v.begin(), v.end(), [](int& x) { return ++x > 0; }) >= 0);
}

// std::ranges::end of the program's own class calls its end(), which
// may write; also in a statement.
struct Bag {
  std::vector<int> v{1, 2};
  int calls = 0;
  // rules: STN-21
  // expect: stone: assuming
  std::vector<int>::iterator begin() { return v.begin(); }
  // rules: STN-21
  // expect: not-stone: return type std::vector<int>::iterator
  std::vector<int>::iterator end() {
    ++calls;
    return v.end();
  }
};

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'std::ranges::__access::_End::operator()<Bag &>' modifies its arguments
void own_end_in_assert() {
  Bag b;
  assert(std::ranges::end(b) == std::ranges::end(b));
}

// rules: STN-21
// expect: not-stone: side effect inside expression: call to 'std::ranges::__access::_End::operator()<Bag &>' modifies its arguments
int own_end_next_to_read() {
  Bag b;
  int n = (std::ranges::end(b) == std::ranges::end(b)) + b.calls;
  return n;
}
