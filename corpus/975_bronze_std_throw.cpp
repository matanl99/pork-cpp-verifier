// A std function whose exception its arguments decide (a checked access,
// a position, an empty optional) is an exit as a throw is (BRZ-2): a caller
// that catches it sees the outputs as they are at the call. Which std
// functions throw only for resources is a list; any other may throw. A
// function on the list that runs code of the program that may throw (an
// element's operator<, a lambda) is an exit too.

// std-trust: builtin
#include <pork/annotations.hpp>
#include <algorithm>
#include <array>
#include <cstdint>
#include <bitset>
#include <map>
#include <optional>
#include <print>
#include <stdexcept>
#include <set>
#include <string>
#include <unordered_set>
#include <variant>
#include <vector>

struct Key {
  int v;
  // rules: STN-83
  // expect: stone: assuming throws std::invalid_argument
  bool operator<(const Key& o) const {
    if (v < 0) throw std::invalid_argument("negative key");
    return v < o.v;
  }
};

// out_of_range for i past the end: out keeps its entry value then.
// rules: BRZ-2
// expect: stone: not bronze: out depends on i, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void checked_index(int& out, int a, const std::vector<int>& v, std::size_t i) {
  PORK_DEPENDS(out, a);
  (void)v.at(i);
  out = a;
}

// Allowed when the requirement names what decides the throw and the entry
// value.
// rules: BRZ-2
// expect: bronze: assuming
void checked_index_allowed(int& out, int a, const std::vector<int>& v, std::size_t i) {
  PORK_DEPENDS(out, a, v, i, out);
  (void)v.at(i);
  out = a;
}

// The write before the call has an effect: a caller that catches sees it
// (BRZ-7 does not call it unused).
// rules: BRZ-2, BRZ-7
// expect: stone: not bronze: out depends on o, which PORK_DEPENDS does not allow;
// expect-violation
void value_after_write(int& out, int a, const std::optional<int>& o) {
  PORK_DEPENDS(out, a);
  out = a;
  (void)o.value();
  out = a + 1;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void position(int& out, int a, const std::string& s, std::size_t p) {
  PORK_DEPENDS(out, a);
  (void)s.substr(p);
  out = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow (+1 more)
// expect-violation
void alternative(int& out, int a, const std::variant<int, long>& v) {
  PORK_DEPENDS(out, a);
  (void)std::get<int>(v);
  out = a;
}

// A position after a string, in a constructor or a member, and a bitset
// from characters: not named one by one, they are not on the list.
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void from_position(int& out, int a, const std::string& s) {
  PORK_DEPENDS(out, a);
  (void)std::string(s, 3);
  out = a;
}
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void append_position(int& out, int a, const std::string& s) {
  PORK_DEPENDS(out, a);
  std::string t = "x";
  t.append(s, 3, 1);
  out = a;
}
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void bits_from_text(int& out, int a, const std::string& s) {
  PORK_DEPENDS(out, a);
  (void)std::bitset<8>(s);
  out = a;
}

// std::map::count and std::max run Key::operator<, which throws.
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void throwing_order(int& out, int a, const std::map<Key, int>& m) {
  PORK_DEPENDS(out, a);
  (void)m.count(Key{1});
  out = a;
}
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void throwing_max(int& out, int a, const Key& k) {
  PORK_DEPENDS(out, a);
  (void)std::max(Key{1}, k);
  out = a;
}
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void throwing_predicate(int& out, int a, const std::vector<int>& v) {
  PORK_DEPENDS(out, a);
  (void)std::count_if(v.begin(), v.end(), [](int e) {
    if (e < 0) throw std::invalid_argument("negative");
    return e > 3;
  });
  out = a;
}

// A specialization of std::hash or std::less that the program writes is
// code of the program, though it is declared in namespace std.
struct Tag {
  int k;
  // rules: BRZ-2
  // expect: stone
  bool operator==(const Tag&) const = default;
};
template <>
struct std::hash<Tag> {
  // rules: STN-83
  // expect: stone: assuming throws std::invalid_argument
  std::size_t operator()(const Tag& t) const {
    if (t.k < 0) throw std::invalid_argument("negative tag");
    return static_cast<std::size_t>(t.k);
  }
};
struct Rank {
  int r;
};
template <>
struct std::less<Rank> {
  // rules: STN-83
  // expect: stone: assuming throws std::invalid_argument
  bool operator()(const Rank& a, const Rank& b) const {
    if (a.r < 0 || b.r < 0) throw std::invalid_argument("negative rank");
    return a.r < b.r;
  }
};
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void own_hash(int& out, int a, const std::unordered_set<Tag>& s, int k) {
  PORK_DEPENDS(out, a);
  (void)s.count(Tag{k});
  out = a;
}
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void own_order(int& out, int a, const std::set<Rank>& s, int r) {
  PORK_DEPENDS(out, a);
  (void)s.count(Rank{r});
  out = a;
}

// Only the member specialized: the class is the library's, the member the
// program's.
struct Grade {
  int g;
};
template <>
// rules: STN-83
// expect: stone: assuming throws std::invalid_argument
constexpr bool std::less<Grade>::operator()(const Grade& a, const Grade& b) const {
  if (a.g < 0 || b.g < 0) throw std::invalid_argument("negative grade");
  return a.g < b.g;
}
// rules: BRZ-2
// expect: stone: not bronze: out depends on
// expect-violation
void own_member_order(int& out, int a, const std::set<Grade>& s, int g) {
  PORK_DEPENDS(out, a);
  (void)s.count(Grade{g});
  out = a;
}

// Not exits: an unchecked index, a position left to its default, value_or,
// and a call in a noexcept function, where the exception ends the program.
// rules: BRZ-2
// expect: bronze: assuming
void unchecked(int& out, int a, const std::vector<int>& v, std::size_t i) {
  PORK_DEPENDS(out, a);
  (void)v[i];
  out = a;
}
// rules: BRZ-2
// expect: bronze: assuming
void whole(int& out, int a, const std::string& s) {
  PORK_DEPENDS(out, a);
  (void)s.substr();
  out = a;
}
// rules: BRZ-2
// expect: bronze: assuming
void with_default(int& out, int a, const std::optional<int>& o) {
  PORK_DEPENDS(out, a);
  (void)o.value_or(0);
  out = a;
}
// rules: BRZ-2
// expect: bronze: assuming
void in_noexcept(int& out, int a, const std::vector<int>& v, std::size_t i) noexcept {
  PORK_DEPENDS(out, a);
  (void)v.at(i);
  out = a;
}

// On the list: growing a vector (std::bad_alloc only), std::max of ints,
// and std::println with a checked format string.
// rules: BRZ-2
// expect: bronze: assuming
void on_the_list(int& out, int a, std::vector<int>& v, int b) {
  PORK_DEPENDS(out, a);
  v.push_back(std::max(b, 0));
  std::println("{}", b);
  out = a;
}

// A caller that catches the exception: Stone (STN-175).
// rules: BRZ-2
// expect: stone: assuming
int caller(const std::vector<int>& v, std::size_t i) {
  int out = 7;
  try {
    checked_index(out, 1, v, i);
  } catch (const std::out_of_range&) {
    return out;
  }
  return out;
}

// std::length_error from a size: an int that may be negative, or a size_t
// that may pass max_size(), decides whether the call throws.
// rules: BRZ-2
// expect: stone: not bronze: out depends on n, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void resize_by_int(int& out, int a, std::vector<int>& v, int n) {
  PORK_DEPENDS(out, a);
  v.resize(n);
  out = a;
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on n, which PORK_DEPENDS does not allow (+1 more)
// expect-violation
void vector_of_size(int& out, int a, std::size_t n) {
  PORK_DEPENDS(out, a);
  std::vector<int> v(n);
  out = a + static_cast<int>(v.size());
}

// rules: BRZ-2
// expect: stone: not bronze: out depends on n, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void append_count(int& out, int a, std::string& s, std::size_t n) {
  PORK_DEPENDS(out, a);
  s.append(n, 'x');
  out = a;
}

// A size known to fit: a constant, an unsigned of 32 bits, an existing size.
// rules: BRZ-2
// expect: bronze: assuming
void resize_known(int& out, int a, std::vector<int>& v, std::uint32_t n, const std::string& s) {
  PORK_DEPENDS(out, a);
  v.resize(10);
  v.reserve(n);
  v.resize(s.size());
  out = a;
}

// An existing size fits only where max_size() is at least what memory can
// hold: a vector of huge elements has a small max_size().
using Huge = std::array<char, (std::size_t{1} << 40)>;
// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow (+2 more)
// expect-violation
void huge_from_size(int& out, int a, std::vector<Huge>& v, const std::string& s) {
  PORK_DEPENDS(out, a);
  v.resize(s.size());
  out = a;
}

// insert, append and replace add to the size the object has: a count fits
// only in the room above it.
// rules: BRZ-2
// expect: stone: not bronze: out depends on out, which PORK_DEPENDS does not allow (+1 more)
// expect-violation
void insert_near_max(int& out, int a, std::vector<char>& v) {
  PORK_DEPENDS(out, a);
  v.insert(v.end(), 9223372036854775807ull, 'x');
  out = a;
}

// rules: BRZ-2
// expect: bronze: assuming
void insert_small(int& out, int a, std::vector<char>& v, std::string& s, std::uint32_t n) {
  PORK_DEPENDS(out, a);
  v.insert(v.end(), 3, 'x');
  v.insert(v.end(), s.size(), 'y');
  s.append(n, 'z');
  out = a;
}
