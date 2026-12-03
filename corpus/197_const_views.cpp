// Djup const för vyer (STN-123): en const std::span<T> med skrivbara element
// får bara användas läsande (STN-70), också genom iteratorer och kopior.
// Körningarna ger 1 när vektorn bakom en const-vy har ändrats.

#include <algorithm>
#include <memory>
#include <span>
#include <vector>

struct Item {
  unsigned n;
};
using P = std::unique_ptr<Item>;

struct HS {
  std::span<unsigned> s;
};
struct HP {
  std::span<P> s;
};
struct Wrap {
  HS h;
};

// --- Iteratorer ---

// rules: STN-123
// expect: not-stone: range-for variable 'x' gives write access through a const std::span<unsigned int> (its const is shallow; only reads are allowed)
void range_for(const HS& h) {
  for (unsigned& x : h.s) x = 0;
}

// rules: STN-123
// expect: not-stone: range-for variable 'x' gives write access through a const std::span<unsigned int>
void range_for_auto(const HS& h) {
  for (auto&& x : h.s) x = 0;
}

// rules: STN-123
// expect: not-stone: range-for variable 'p' gives write access through a const std::span<P>
void empty_all(const HP& h) {
  for (P& p : h.s) p.reset();
}

// rules: STN-123, STN-153
// expect: not-stone: writable access through a view read from a const object (only reads are allowed)
void iterator_loop(const HS& h) {
  for (auto it = h.s.begin(); it != h.s.end(); ++it) *it = 0;
}

// rules: STN-123, STN-153
// expect: not-stone: writable access through a view read from a const object (only reads are allowed)
void reverse_begin(const HS& h) {
  if (h.s.empty()) return;
  auto it = h.s.rbegin();
  *it = 0;
}

// rules: STN-123
// expect: not-stone: writable view through a const std::span<unsigned int>
void fill(const HS& h) {
  std::fill(h.s.begin(), h.s.end(), 0u);
}

// rules: STN-123
// expect: not-stone: passes a const std::span<unsigned int> to 'std::ranges::fill'
void ranges_fill(const HS& h) {
  std::ranges::fill(h.s, 0u);
}

struct Cells {
  std::span<unsigned> s;
  // rules: STN-123
  // expect: not-stone: range-for variable 'x' gives write access through a const std::span<unsigned int>
  void clear() const {
    for (unsigned& x : s) x = 0;
  }
};

// --- Kopior till en icke-const vy ---

// rules: STN-123, STN-153
// expect: not-stone: writable access through a view read from a const object (only reads are allowed)
void copy_to_mutable(const HS& h) {
  std::span<unsigned> t = h.s;
  if (!t.empty()) t[0] = 1;
}

// rules: STN-123, STN-153
// expect: not-stone: writable access through a view read from a const object (only reads are allowed)
void first(const HS& h) {
  if (h.s.empty()) return;
  auto t = h.s.first(1);
  t[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const HS gives write access
void copy_struct(const HS& h) {
  HS c = h;
  if (!c.s.empty()) c.s[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const Wrap gives write access
void copy_nested(const Wrap& w) {
  Wrap c = w;
  if (!c.h.s.empty()) c.h.s[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const std::span<unsigned int> gives write access
void aggregate(const HS& h) {
  HS c{h.s};
  if (!c.s.empty()) c.s[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const HS gives write access
void binding(const HS& h) {
  auto [s] = h;
  if (!s.empty()) s[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const std::span<unsigned int> gives write access
void assign(const HS& h) {
  std::span<unsigned> t;
  t = h.s;
  if (!t.empty()) t[0] = 1;
}

// rules: STN-123, STN-153
// expect: not-stone: writable access through a view read from a const object (only reads are allowed)
void copy_param(const std::span<unsigned>& s) {
  std::span<unsigned> t = s;
  if (!t.empty()) t[0] = 1;
}

// En värdeparameter: skrivningen syns i signaturen.
// rules: STN-123
// expect: stone: assuming type std::span
void set_first(std::span<unsigned> s) {
  if (!s.empty()) s[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const std::span<unsigned int> gives write access
void pass_span(const HS& h) {
  set_first(h.s);
}

// rules: STN-123
// expect: stone: assuming type std::span
void set_in(HS c) {
  if (!c.s.empty()) c.s[0] = 1;
}

// rules: STN-123
// expect: not-stone: copy of a const HS gives write access
void pass_struct(const HS& h) {
  set_in(h);
}

// rules: STN-123
// expect: not-stone: copy of a const std::span<unsigned int> gives write access
std::span<unsigned> give_back(const HS& h) {
  return h.s;
}

struct Keep {
  std::span<unsigned> s;
  // rules: STN-123
  // expect: not-stone: copy of a const std::span<unsigned int> gives write access
  explicit Keep(const HS& h) : s(h.s) {}
};

// --- Läsning (Stone) ---

// rules: STN-123, STN-70
// expect: stone: assuming type std::span
unsigned read_index(const HS& h) {
  return h.s.empty() ? 0u : h.s[0];
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned range_for_read(const HS& h) {
  unsigned sum = 0;
  for (const unsigned& x : h.s) sum = sum | x;
  return sum;
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned range_for_copy(const HS& h) {
  unsigned sum = 0;
  for (unsigned x : h.s) sum = sum | x;
  return sum;
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned read_only_view(const HS& h) {
  std::span<const unsigned> r = h.s;
  return r.empty() ? 0u : r[0];
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned const_copy(const HS& h) {
  const std::span<unsigned> t = h.s;
  return t.empty() ? 0u : t[0];
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned const_struct_copy(const HS& h) {
  const HS c = h;
  return c.s.empty() ? 0u : c.s[0];
}

// rules: STN-123
// expect: stone: assuming type std::span
bool sizes(const HS& h) {
  return h.s.size() == h.s.first(0).size() + h.s.size() && h.s.begin() == h.s.begin();
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned pass_const(const HS& h) {
  return read_index(h);
}

// rules: STN-123
// expect: stone: assuming type std::span
unsigned capture_read(const HS& h) {
  auto f = [h]() { return h.s.empty() ? 0u : h.s[0]; };
  return f();
}

// Ägs vektorn själv blir allt detta vanliga skrivningar.
// rules: STN-123
// expect: stone: assuming type std::allocator, type std::span, type std::vector
void own_span(std::vector<unsigned>& v) {
  std::span<unsigned> s = v;
  for (unsigned& x : s) x = 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
// 1 om f ändrade vektorn bakom en const HS&.
template <typename F>
int changes(F f) {
  std::vector<unsigned> v{5, 6};
  const HS h{v};
  f(h);
  return (v[0] == 5u && v[1] == 6u) ? 0 : 1;
}
PORK_RUN_CASES(
    {"range_for", [] { return changes(range_for); }},
    {"range_for_auto", [] { return changes(range_for_auto); }},
    {"empty_all",
     [] {
       std::vector<P> v;
       v.push_back(std::make_unique<Item>(Item{1}));
       const HP h{v};
       empty_all(h);
       return v[0] ? 0 : 1;
     }},
    {"iterator_loop", [] { return changes(iterator_loop); }},
    {"reverse_begin", [] { return changes(reverse_begin); }},
    {"fill", [] { return changes(fill); }},
    {"ranges_fill", [] { return changes(ranges_fill); }},
    {"Cells::clear",
     [] {
       std::vector<unsigned> v{5, 6};
       const Cells c{v};
       c.clear();
       return v[0] == 5u ? 0 : 1;
     }},
    {"copy_to_mutable", [] { return changes(copy_to_mutable); }},
    {"first", [] { return changes(first); }},
    {"copy_struct", [] { return changes(copy_struct); }},
    {"copy_nested",
     [] {
       std::vector<unsigned> v{5, 6};
       const Wrap w{HS{v}};
       copy_nested(w);
       return v[0] == 5u ? 0 : 1;
     }},
    {"aggregate", [] { return changes(aggregate); }},
    {"binding", [] { return changes(binding); }},
    {"assign", [] { return changes(assign); }},
    {"copy_param",
     [] {
       std::vector<unsigned> v{5, 6};
       const std::span<unsigned> s = v;
       copy_param(s);
       return v[0] == 5u ? 0 : 1;
     }},
    {"pass_span", [] { return changes(pass_span); }},
    {"pass_struct", [] { return changes(pass_struct); }},
    {"give_back",
     [] {
       std::vector<unsigned> v{5, 6};
       const HS h{v};
       std::span<unsigned> s = give_back(h);
       s[0] = 1;
       return v[0] == 5u ? 0 : 1;
     }},
    {"Keep::Keep",
     [] {
       std::vector<unsigned> v{5, 6};
       const HS h{v};
       Keep k(h);
       return k.s.size() == 2u ? 0 : 1;
     }},
    {"read_index", [] { return changes([](const HS& h) { (void)read_index(h); }); }},
    {"range_for_read", [] { return changes([](const HS& h) { (void)range_for_read(h); }); }},
    {"range_for_copy", [] { return changes([](const HS& h) { (void)range_for_copy(h); }); }},
    {"read_only_view", [] { return changes([](const HS& h) { (void)read_only_view(h); }); }},
    {"const_copy", [] { return changes([](const HS& h) { (void)const_copy(h); }); }},
    {"const_struct_copy", [] { return changes([](const HS& h) { (void)const_struct_copy(h); }); }},
    {"sizes", [] { return changes([](const HS& h) { (void)sizes(h); }); }},
    {"pass_const", [] { return changes([](const HS& h) { (void)pass_const(h); }); }},
    {"capture_read", [] { return changes([](const HS& h) { (void)capture_read(h); }); }},
    {"own_span",
     [] {
       std::vector<unsigned> v{5, 6};
       own_span(v);
       return v[0] == 0u ? 0 : 1;
     }})
#endif
