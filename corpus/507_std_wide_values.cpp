// STN-4: std::hash of scalars and strings, std::any with values, and the
// flat containers are trusted where their contract is wide. The narrow
// forms are rejected: sorted_unique and replace() (the input must already
// be sorted), flat_map(keys, values) (same length), a loan or a non-stone
// copy or destructor inside std::any. any_cast of a pointer may give null.
// std-trust: builtin
#include <any>
#include <cstddef>
#include <flat_map>
#include <flat_set>
#include <functional>
#include <string>
#include <string_view>
#include <vector>

// rules: STN-4
// expect: stone: assuming
std::size_t mixed_hash(const std::string& name, long id) {
  return std::hash<std::string>{}(name) + 31 * std::hash<long>{}(id);
}

// rules: STN-4
// expect: stone: assuming
double stored_or_zero(const std::any& box) {
  return box.has_value() ? std::any_cast<double>(box) : 0.0;
}

// rules: STN-4
// expect: stone: assuming
std::size_t label_length(const std::string& text) {
  const std::any box = text;
  return std::any_cast<const std::string&>(box).size();
}

// rules: STN-4
// expect: stone: assuming
int distinct_sum(const std::vector<int>& xs) {
  std::flat_set<int> seen(xs);
  int total = 0;
  for (const int x : seen) total += x;
  return total;
}

// rules: STN-4
// expect: stone: assuming
int tally_mod(const std::vector<int>& xs, int k) {
  std::flat_map<int, int> counts;
  for (int x : xs) counts[x % 4] += 1;
  return counts.contains(k) ? counts.at(k) : 0;
}

// rules: STN-4
// expect: stone: assuming
std::size_t repeats(const std::vector<int>& xs, int x) {
  std::flat_multiset<int> bag(xs.begin(), xs.end());
  return bag.count(x);
}

// rules: STN-4
// expect: presorted: not-stone: with std::sorted_unique
std::size_t presorted(const std::vector<int>& xs) {
  std::flat_set<int> s(std::sorted_unique, xs);
  return s.size();
}

// rules: STN-4
// expect: swap_in: not-stone: must be sorted
std::size_t swap_in(std::flat_set<int>& s, std::vector<int> xs) {
  s.replace(std::move(xs));
  return s.size();
}

// rules: STN-4
// expect: zip_map: not-stone: separate keys and values
std::size_t zip_map(const std::vector<int>& ks, const std::vector<int>& vs) {
  std::flat_map<int, int> m(ks, vs);
  return m.size();
}

// rules: STN-4
// expect: peek_pointer: stone: assuming
bool peek_pointer(const std::any& box) { return std::any_cast<int>(&box) != nullptr; }

// [any.nonmembers]: any_cast<int>(&box) is null when box holds no int.
// rules: STN-4
// expect: read_unchecked: not-stone: loans: dereferences 'p', which may be null
int read_unchecked(const std::any& box) {
  const int* p = std::any_cast<int>(&box);
  return *p;
}

// rules: STN-4
// expect: read_checked: stone: assuming
int read_checked(const std::any& box) {
  if (const int* p = std::any_cast<int>(&box)) return *p;
  return 0;
}

// The pointer points into box: it ends when box changes.
// rules: STN-4
// expect: kept_over_reset: not-stone: loans: changes 'box' while 'p' borrows 'box[*]' and is used later
int kept_over_reset(std::any box) {
  int* p = std::any_cast<int>(&box);
  box.reset();
  return p != nullptr ? *p : 0;
}

// rules: STN-4
// expect: boxed_view: not-stone: which borrows
std::size_t boxed_view() {
  std::any box;
  {
    const std::string word = "temporary";
    box = std::string_view(word);
  }
  return box.has_value() ? 1U : 0U;
}

// A class that holds a reference borrows as a view does: its loan would
// leave with the box, and its destructor could write through it.
struct Borrowing {
  const int& r;
};
struct Slot {
  const int* p;
};
struct Clearing {
  Slot& slot;
  // rules: STN-172
  // expect: Clearing::~Clearing: stone
  ~Clearing() { slot.p = nullptr; }
};

// rules: STN-4
// expect: boxed_reference: not-stone: std::any with Borrowing, which borrows
std::any boxed_reference() {
  int x = 1;
  return std::any(Borrowing{x});
}

// rules: STN-4
// expect: emplaced_reference: not-stone: std::any with Borrowing, which borrows
bool emplaced_reference(const int& x) {
  std::any box;
  box.emplace<Borrowing>(x);
  return box.has_value();
}

// rules: STN-4
// expect: made_reference: not-stone: std::any with Borrowing, which borrows
bool made_reference(const int& x) {
  std::any box = std::make_any<Borrowing>(x);
  return box.has_value();
}

// rules: STN-4, STN-172
// expect: boxed_clearing: not-stone: std::any with Clearing, which borrows
int boxed_clearing(Slot& slot) {
  {
    std::any box = Clearing{slot};
    if (slot.p == nullptr) return 0;
  }
  return *slot.p;
}

int destroyed_count = 0;
struct Tracked {
  int id;
  // rules: STN-22
  // expect: Tracked::~Tracked: not-stone
  ~Tracked() { ++destroyed_count; }
};
// rules: STN-4
// expect: boxed_tracked: not-stone: calls non-stone 'Tracked::~Tracked'
bool boxed_tracked(const Tracked& t) {
  std::any box = t;
  return box.has_value();
}

// rules: STN-4
// expect: stale_value: not-stone: loans
int stale_value(std::flat_map<int, int>& m) {
  int& first = m[1];
  m[2] = 7;
  return first;
}

// rules: STN-177
// expect: loose_order: not-stone: not a strict weak ordering
std::size_t loose_order(const std::vector<int>& xs) {
  std::flat_set<int, std::less_equal<int>> s(xs.begin(), xs.end());
  return s.size();
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES({"mixed_hash", [] { return mixed_hash("ab", 3) == mixed_hash("ab", 3) ? 0 : 1; }},
               {"stored_or_zero", [] { return stored_or_zero(std::any(2.5)) == 2.5 && stored_or_zero(std::any()) == 0.0 ? 0 : 1; }},
               {"label_length", [] { return label_length("four") == 4 ? 0 : 1; }},
               {"distinct_sum", [] { return distinct_sum({4, 1, 4, 2}) == 7 && distinct_sum({}) == 0 ? 0 : 1; }},
               {"tally_mod", [] { return tally_mod({1, 5, 2, 9}, 1) == 3 && tally_mod({}, 0) == 0 ? 0 : 1; }},
               {"repeats", [] { return repeats({3, 3, 1}, 3) == 2 ? 0 : 1; }},
               {"presorted", [] { return presorted({3, 1, 3}) >= 0 ? 0 : 1; }},
               {"zip_map", [] { return zip_map({1, 2, 3}, {1}) >= 0 ? 0 : 1; }},
               {"stale_value", [] { std::flat_map<int, int> m; return stale_value(m); }})
#endif
