// pork-args: --silver
//
// The help entries for Silver's reasons (docs/help/HLP-*.md), as in
// 602_help_entries.cpp: the entries' "before" examples, each with the entry
// its verdict names. `(not named)`: the entry quotes the verdict, but the
// reason is one that other cases give too, so the line names no entry.

// std-trust: builtin
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <pork/annotations.hpp>
#include <span>
#include <vector>

// rules: SLV-18
// expect: stone: not silver: postcondition
int clamp(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  PORK_POST(int r, r >= 0 && r <= 100);
  return x;
}

// help: HLP-RELIES-1
// rules: SLV-18
// expect: stone: not silver: relies on the unproven postcondition of 'clamp'
int percent_of(int x) {
  PORK_PRE(x >= 0 && x <= 1000);
  return 100 / (clamp(x) + 1);
}

constexpr std::size_t kMax = std::size_t{1} << 20;

struct Sum {
  std::uint32_t total;
};

// rules: SLV-67
// expect: silver: assuming
bool add_block(std::size_t k, std::span<const std::uint8_t, 4> block, Sum& s) {
  PORK_PRE(k <= kMax && s.total <= (k << 8));
  PORK_POST(bool, s.total <= ((k + 4) << 8));
  for (std::uint8_t b : block) s.total += b;
  return true;
}

// Without a bound on the size the next round's precondition does not follow.
// help: HLP-LOOPINV-1
// rules: SLV-125
// expect: stone: not silver: loop invariant: the postcondition of 'add_block' keeps its precondition
std::uint32_t total_unbounded(std::span<const std::uint8_t> in) {
  // A leading zero denotes an empty payload. Reading it also exercises
  // the any-size retry (SLV-130), where the invariant fails past kMax.
  if (!in.empty() && in.front() == 0) return 0;
  Sum s{0};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
    if (!add_block(k, in.subspan(k).first<4>(), s)) break;
  return s.total;
}

// The invariant does not hold before the first round: a precondition, as
// any call's.
// help: HLP-LOOPINV-1 (not named)
// rules: SLV-125
// expect: stone: not silver: precondition of 'add_block'
std::uint32_t total_from_one(std::span<const std::uint8_t> in) {
  PORK_PRE(in.size() <= kMax);
  Sum s{1};
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4)
    if (!add_block(k, in.subspan(k).first<4>(), s)) break;
  return s.total;
}

// help: HLP-PRE-WRAP-1
// rules: SLV-136
// expect: stone: not silver: precondition of 'std::span::operator[]': index < size()
int last_of(std::span<const int> s, std::size_t off, std::size_t len) {
  PORK_PRE(len > 0 && off + len <= s.size());
  return s[off + len - 1];
}

// rules: SLV-136
// expect: silver: assuming
int last_of_fixed(std::span<const int> s, std::size_t off, std::size_t len) {
  PORK_PRE(len > 0 && off <= s.size() && s.size() - off >= len);
  return s[off + len - 1];
}

struct Scan {
  bool done;
  std::uint32_t count;
};

// rules: SLV-125
// expect: silver: assuming
void scan_block(std::size_t k, std::span<const std::uint8_t, 4> block, Scan& s) {
  PORK_PRE(k <= kMax && s.count <= k);
  PORK_POST(void, s.count <= k + 4);
  if (s.done) return;
  for (std::uint8_t b : block) {
    if (b == 0) {
      s.done = true;
      return;
    }
    s.count += 1;
  }
}

// Silver, with a note on stderr at the call.
// help: HLP-FAST-BREAK-1 (not named)
// rules: SLV-142
// expect: silver: assuming
std::uint32_t length_of(std::span<const std::uint8_t> in) {
  PORK_PRE(in.size() <= kMax);
  Scan s{false, 0};
  // expect-note: 'scan_block' does nothing once 's.done' holds
  for (std::size_t k = 0; k + 4 <= in.size(); k += 4) scan_block(k, in.subspan(k).first<4>(), s);
  return s.count;
}

struct Counter {
  int count;
  int limit;
};

// rules: SLV-18
// expect: silver
void reset(Counter& c) {
  PORK_POST(void, c.limit == PORK_OLD(c.limit));
  c.count = 0;
}

// rules: SLV-18
// expect: silver
int room(const Counter& c) {
  PORK_PRE(c.count == 0 && c.limit >= 0);
  return c.limit - c.count;
}

// help: HLP-POST-1
// rules: SLV-143
// expect: stone: not silver: precondition of 'room' at
// expect: stone: (with the body of 'reset' in place of its contract the proof holds: its postcondition says too little)
int fresh_room(Counter& c) {
  PORK_PRE(c.limit >= 0);
  reset(c);
  return room(c);
}

// rules: SLV-125
// expect: silver: std::span size <= PTRDIFF_MAX / element size
std::optional<std::size_t> find(std::span<const int> a, int x) {
  PORK_PRE(a.size() <= kMax);
  for (std::size_t i = 0; i < a.size(); ++i)
    if (a[i] == x) return i;
  return std::nullopt;
}

// help: HLP-OPTIONAL-1
// rules: SLV-23
// expect: stone: not silver: precondition of 'std::optional::operator*': has_value()
int use(const std::array<int, 4>& a, int x) { return a[*find(a, x)]; }

struct Slot {
  int v;
};

// help: HLP-OPTIONAL-1
// rules: SLV-23
// expect: stone: not silver: precondition of 'std::optional::operator->': has_value()
int slot_value(const std::optional<Slot>& s) { return s->v; }

// help: HLP-OPTIONAL-1
// rules: SLV-23
// expect: stone: not silver: std::optional::value throws std::bad_optional_access: !has_value()
int count_or_fail(const std::optional<int>& n) { return n.value(); }

struct Samples {
  std::unique_ptr<int[]> data;
  std::size_t count = 0;
  // help: HLP-UARRAY-1
  // rules: SLV-146
  // expect: stone: not silver: precondition of 'std::unique_ptr<T[]>::operator[]': get() != nullptr
  int at(std::size_t i) const {
    PORK_PRE(i < count);
    return data[i];
  }
};

// help: HLP-UARRAY-1
// rules: SLV-146
// expect: stone: not silver: precondition of 'std::unique_ptr<T[]>::operator[]': index < number of elements
int last_of(int n) {
  PORK_PRE(n >= 1 && n <= 16);
  auto buf = std::make_unique<int[]>(static_cast<std::size_t>(n));
  return buf[n];
}

struct Node {
  int value = 0;
  std::vector<Node> kids;
};

// help: HLP-RECURSIVE-1
// rules: SLV-24
// expect: stone: not silver: cannot translate to C: recursive type Node (not translated yet)
long tree_total(const Node& n) {
  long s = n.value;
  for (const Node& k : n.kids) s += tree_total(k);
  return s;
}

// The entry's "after": the nodes in one table, linked by index.
struct TableNode {
  int value = 0;
  std::size_t parent = 0;
};
struct Table {
  std::vector<TableNode> nodes;
};

// rules: SLV-24
// expect: silver: std::vector size <= 16
long table_total(const Table& t) {
  long s = 0;
  for (const TableNode& n : t.nodes) s += n.value;
  return s;
}

// rules: SLV-24
// expect: silver: std::vector size <= 16
std::size_t table_add(Table& t, std::size_t parent, int value) {
  PORK_PRE(parent < t.nodes.size());
  t.nodes.push_back(TableNode{value, parent});
  return t.nodes.size() - 1;
}

// rules: SLV-24
// expect: silver: std::vector size <= 16
std::size_t table_depth(const Table& t, std::size_t i) {
  PORK_PRE(i < t.nodes.size());
  std::size_t d = 0;
  while (i != 0) {
    const std::size_t p = t.nodes[i].parent;
    if (p >= i) break;
    i = p;
    ++d;
  }
  return d;
}

// HLP-WHOLE-SPAN-1: the loop runs over src, the step writes out whole.
// The step itself uses both spans in place: any size (SLV-130).
// rules: SLV-17, SLV-130
// expect: silver: assuming std::span size <= PTRDIFF_MAX / element size
bool put_copy(std::size_t k, std::span<const std::uint8_t> src, std::span<std::uint8_t> out) {
  PORK_PRE(true);
  PORK_POST(bool, true);
  if (k >= src.size() || k >= out.size()) return false;
  out[k] = src[k];
  return true;
}

// Unrolled within the model, with a note on stderr at the argument.
// help: HLP-WHOLE-SPAN-1 (not named)
// rules: SLV-125
// expect: silver: assuming std::span size <= 16
bool copy_over(std::span<const std::uint8_t> src, std::span<std::uint8_t> out) {
  for (std::size_t k = 0; k < src.size(); ++k)
    // expect-note: the loop is unrolled, not proved by induction (SLV-125): 'out', a std::span whose elements 'put_copy' may write, is passed whole
    if (!put_copy(k, src, out)) return false;
  return true;
}

// HLP-KEPT-SIZE-1: the step gets the vector of the loop's condition by
// reference, and its contract does not keep the size.
// rules: SLV-17
// expect: silver: assuming std::vector size <= PTRDIFF_MAX / element size
bool put_slice(std::vector<std::uint8_t>& out, std::size_t from) {
  PORK_PRE(from <= out.size());
  PORK_POST(bool, true);
  for (std::size_t k = 0; k < 4; ++k) {
    if (k >= out.size() - from) return true;
    out[from + k] = 0;
  }
  return true;
}

// Unrolled within the model, with a note on stderr at the argument.
// help: HLP-KEPT-SIZE-1 (not named)
// rules: SLV-125
// expect: silver: assuming std::vector size <= 16
bool clear_slices(std::vector<std::uint8_t>& out) {
  for (std::size_t from = 0; from < out.size(); from += 4)
    // expect-note: the loop is unrolled, not proved by induction (SLV-125): 'put_slice' gets 'out', the container of the loop's condition, by reference, and its contract does not keep the size; add 'PORK_UNCHANGED(out.size());' to 'put_slice'
    if (!put_slice(out, from)) return false;
  return true;
}
