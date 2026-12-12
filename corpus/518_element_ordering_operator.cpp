// STN-177: with no comparator of the program, an ordering algorithm or
// container compares by the elements' own operator< (operator> for
// std::greater, or a user-written operator<=>). That operator is checked
// like a comparator: its form, the strict weak order assumption, and that it
// changes nothing.
// std-trust: builtin
#include <algorithm>
#include <compare>
#include <functional>
#include <set>
#include <utility>
#include <vector>

namespace shelf {
struct Book {
  int pages;
};
// rules: STN-177
// expect: stone
bool operator<(const Book& left, const Book& right) { return left.pages < right.pages; }

struct Crate {
  int weight;
  // rules: STN-177
  // expect: stone
  friend bool operator<(const Crate& left, const Crate& right) { return left.weight <= right.weight; }
};
struct Parcel {
  int weight;
  // rules: STN-177
  // expect: stone
  bool operator<(const Parcel& other) const { return weight <= other.weight; }
};
struct Envelope : Parcel {};
struct Sack {
  int weight;
  // rules: STN-177
  // expect: stone
  bool operator<(const Sack& other) { return weight < other.weight; }
};
struct Bin {
  int weight;
};
// rules: STN-177
// expect: stone
bool operator<(Bin& left, Bin& right) {
  --right.weight;
  return left.weight < right.weight;
}
struct Tray {
  int depth;
  // rules: STN-177
  // expect: stone: assuming
  auto operator<=>(const Tray& other) const { return depth <=> other.depth; }
};
struct Box {
  int side;
  // rules: STN-177
  // expect: stone: assuming
  auto operator<=>(const Box&) const = default;
};
}  // namespace shelf
using namespace shelf;

// rules: STN-177
// expect: stone: strict weak order 'operator<' of Book
void sort_books(std::vector<Book>& books) { std::sort(books.begin(), books.end()); }
// rules: STN-177
// expect: stone: strict weak order 'operator<' of Book
int fewest_pages(const Book& a, const Book& b) { return std::min(a, b).pages; }
// rules: STN-177
// expect: stone: strict weak order 'operator<' of Book
int distinct_books(const std::vector<Book>& books) {
  std::set<Book> seen(books.begin(), books.end());
  return static_cast<int>(seen.size());
}
// rules: STN-177
// expect: stone: strict weak order 'shelf::Tray::operator<=>'
void sort_trays(std::vector<Tray>& trays) { std::sort(trays.begin(), trays.end()); }
// A defaulted operator<=> compares the members: nothing to assume.
// rules: STN-177
// expect: stone: assuming
void sort_boxes(std::vector<Box>& boxes) { std::sort(boxes.begin(), boxes.end()); }

// rules: STN-177
// expect: not-stone: calls std::sort, which compares by 'operator<' of Crate (a <= b), which is not a strict weak ordering
void sort_crates(std::vector<Crate>& crates) { std::sort(crates.begin(), crates.end()); }
// rules: STN-177
// expect: not-stone: which is not a strict weak ordering
void sort_crates_less(std::vector<Crate>& crates) { std::sort(crates.begin(), crates.end(), std::less<>{}); }
// rules: STN-177
// expect: not-stone: orders by 'operator<' of Crate (a <= b)
int distinct_crates(const std::vector<Crate>& crates) {
  std::set<Crate> seen(crates.begin(), crates.end());
  return static_cast<int>(seen.size());
}
// rules: STN-177
// expect: not-stone: which compares by 'shelf::Parcel::operator<' (a <= b)
void sort_envelopes(std::vector<Envelope>& envelopes) { std::sort(envelopes.begin(), envelopes.end()); }
// rules: STN-177
// expect: not-stone: which compares by 'operator<' of Crate (a <= b)
void sort_pairs(std::vector<std::pair<Crate, int>>& pairs) { std::sort(pairs.begin(), pairs.end()); }
// rules: STN-177
// expect: not-stone: which compares by 'shelf::Sack::operator<' (is not const), which may change the elements it compares
void sort_sacks(std::vector<Sack>& sacks) { std::sort(sacks.begin(), sacks.end()); }
// rules: STN-177
// expect: not-stone: (takes 'left' as a non-const reference), which may change the elements it compares
void sort_bins(std::vector<Bin>& bins) { std::sort(bins.begin(), bins.end()); }
