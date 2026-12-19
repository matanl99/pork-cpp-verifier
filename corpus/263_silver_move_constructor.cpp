// SLV-76: en egen flyttkonstruktor översätts och anropas där den körs, med
// källan som pekare (`T&&` från std::move(x) är x självt). I ett ägande fält
// är std::exchange(o.f, nullptr) värdet, och o.f blir tomt. En implicit
// kopia/flytt som skulle köra den (ett yttre objekt), std-typer över klassen
// och return av en lokal (kompilatorn får hoppa över flytten, NRVO)
// översätts inte. Egna kopieringsfunktioner och flyttilldelning: SLV-40.
// pork-args: --silver
#include <cassert>
#include <optional>
#include <tuple>
#include <utility>
#include <variant>
#include <pork/annotations.hpp>

class Owner {
 public:
  // rules: SLV-76
  // expect: silver: assuming
  explicit Owner(int v) : p_(new int(v)) {}
  // rules: SLV-76
  // expect: silver: assuming
  Owner(Owner&& o) noexcept : p_(std::exchange(o.p_, nullptr)) {}
  Owner& operator=(Owner&&) = delete;
  // rules: SLV-76
  // expect: silver: assuming
  ~Owner() { delete p_; }

  // rules: SLV-76
  // expect: silver
  bool has() const { return p_ != nullptr; }
  // rules: SLV-76
  // expect: silver
  int get() const { return p_ ? *p_ : -1; }

 private:
  int* p_;
};

// Källan är tom efteråt, målet har värdet.
// rules: SLV-76
// expect: silver: assuming
void moved_states(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor sets the owning field to null (STN-108)
  assert(!a.has());
  assert(b.has() && b.get() == v);
}

// rules: SLV-76
// expect: stone: not silver: assertion 'a.has()'
void source_still_full(int v) {
  Owner a{v};
  Owner b{std::move(a)};
  // analyzer: cplusplus.Move: the move constructor sets the owning field to null (STN-108)
  assert(a.has());
}

struct Counted {
  int v;
  // rules: SLV-76
  // expect: silver
  explicit Counted(int x) : v(x) {}
  // rules: SLV-76
  // expect: stone: not silver: arithmetic overflow on signed +
  Counted(Counted&& o) noexcept : v(o.v + 1) { o.v = 0; }
  Counted(const Counted&) = delete;
};

// Flyttkonstruktorn körs: overflow för x = INT_MAX.
// rules: SLV-76
// expect: stone: not silver: arithmetic overflow on signed +
int move_counted(int x) {
  Counted a{x};
  Counted b{std::move(a)};
  return b.v;
}

// Flyttkonstruktorn körs verkligen (en bitvis kopia gav b.v == x).
// rules: SLV-76
// expect: silver
int move_small(int x) {
  PORK_PRE(x < 100);
  Counted a{x};
  Counted b{std::move(a)};
  assert(b.v == x + 1);
  return b.v;
}

// --- Översätts inte än ------------------------------------------------------------

struct Outer {
  Counted c;
  int w;
};

// rules: SLV-76
// expect: stone: not silver: cannot translate to C: implicit copy or move of Outer, which runs a user-provided copy or move constructor
int outer_move(int x) {
  PORK_PRE(x < 100);
  Outer a{Counted{x}, 1};
  Outer b{std::move(a)};
  return b.c.v;
}

// rules: SLV-76
// expect: stone: not silver: cannot translate to C: type std::optional<Counted> over struct Counted, whose copy, move or assignment runs a user-provided one
bool in_optional(const std::optional<Counted>& o) { return o.has_value(); }

// Elementtyperna i ett pack (granskning 2026-12-04, G3).
// rules: SLV-76
// expect: stone: not silver: cannot translate to C: type std::tuple<Counted> over
bool in_tuple(const std::tuple<Counted>& t) { return std::get<0>(t).v > 0; }

// rules: SLV-76
// expect: stone: not silver: cannot translate to C: type std::variant<Counted, int> over
bool in_variant(const std::variant<Counted, int>& v) { return v.index() == 0; }

// rules: SLV-76
// expect: stone: not silver: cannot translate to C: type std::tuple<Counted> over
int moved_tuple(int x) {
  PORK_PRE(x < 100);
  std::tuple<Counted> a{Counted{x}};
  std::tuple<Counted> b(std::move(a));
  return std::get<0>(b).v;
}

// Kompilerat hoppar clang över flytten (v == 3); i en konstant utvärdering
// körs den (v == 4).
// rules: SLV-76
// expect: stone: not silver: cannot translate to C: return of a local whose type has a user-provided copy or move constructor
Counted make(int x) {
  PORK_PRE(x < 100);
  Counted c{x};
  return c;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"moved_states", [] { moved_states(3); return 0; }},
    {"source_still_full", [] { source_still_full(3); return 0; }},
    {"Counted::Counted@66", [] { Counted a{2147483647}; Counted b{std::move(a)}; return b.v == 0 ? 0 : 1; }},
    {"move_counted", [] { return move_counted(2147483647) == 0 ? 0 : 1; }},
    {"move_small", [] { return move_small(3) == 4 ? 0 : 1; }},
    {"outer_move", [] { return outer_move(3) == 4 ? 0 : 1; }},
    {"make", [] { int v = make(3).v; return v == 3 || v == 4 ? 0 : 1; }})
#endif
