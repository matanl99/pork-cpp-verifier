// En egen destruktor kan läsa lånen i objektet (STN-62, STN-68): ett objekt
// vars förstörelse kör egen kod använder sina lån när det förstörs, inte bara
// vid sista uttryckliga användningen. Det lånade måste leva lika länge som
// objektet. Lokaler och fält förstörs i omvänd ordning, värdeparametrar efter
// funktionens lokaler.
// Hittat i en granskning (stödmatrisen, false_stone_borrowing_destructor).
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

struct Watch {
  std::span<const unsigned> s;
  // rules: STN-68
  // expect: stone: assuming
  ~Watch() {
    unsigned t = 0;
    for (const unsigned x : s) t = t | x;
    static_cast<void>(t);
  }
};

struct WatchStr {
  std::string_view v;
  // rules: STN-68
  // expect: stone: assuming
  ~WatchStr() {
    unsigned n = 0;
    for (const char c : v) n = n + (c == 'a' ? 1u : 0u);
    static_cast<void>(n);
  }
};

struct Sink {
  std::span<unsigned> s;
  // rules: STN-68
  // expect: stone: assuming
  ~Sink() {
    if (!s.empty()) s[0] = 9;
  }
};

// rules: STN-62, STN-68
// expect: not-stone: loans: 'w' borrows 'd[*]', which goes out of scope at line 52 while 'w''s destructor may use it later
unsigned local_order() {
  Watch w;
  std::vector<unsigned> d{1, 2, 3};
  w.s = d;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'w' borrows 't
unsigned local_order_str() {
  WatchStr w;
  const std::string t = "abcdefghijklmnopqrstuvwxyz0123456789";
  w.v = t;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'w' borrows 'd[*]'
unsigned scope_inner() {
  Watch w;
  {
    const std::vector<unsigned> d{1, 2, 3};
    w.s = d;
  }
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans:
unsigned optional_watch() {
  std::optional<Watch> w{std::in_place};
  std::vector<unsigned> d{1, 2, 3};
  w->s = d;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans:
unsigned owned_watch() {
  auto w = std::make_unique<Watch>();
  std::vector<unsigned> d{1, 2, 3};
  w->s = d;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: changes 'd' while 'w' borrows 'd[*]'
unsigned clear_after_store() {
  std::vector<unsigned> d{1, 2, 3};
  Watch w;
  w.s = d;
  d.clear();
  d.shrink_to_fit();
  return 0;
}

// En värdeparameter förstörs efter funktionens lokaler.
// rules: STN-62, STN-68
// expect: not-stone: loans: 'w' borrows 'd[*]'
unsigned param_borrows_local(Watch w) {
  const std::vector<unsigned> d{1, 2, 3};
  w.s = d;
  return 0;
}

// rules: STN-62, STN-93
// expect: stone: assuming
void attach(Watch& w, const std::vector<unsigned>& d) {
  w.s = d;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'w' borrows a temporary
unsigned temp_attach() {
  Watch w;
  attach(w, std::vector<unsigned>{1, 2, 3});
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'k' borrows 'd[*]'
unsigned sink_writes_dead() {
  Sink k;
  std::vector<unsigned> d{1, 2, 3};
  k.s = d;
  return 0;
}

// Fält förstörs i omvänd deklarationsordning: data före w.
struct MemberOrder {
  Watch w;
  std::vector<unsigned> data;
};
struct MemberOrderOk {
  std::vector<unsigned> data;
  Watch w;
};
struct Outer {
  MemberOrder m;
  unsigned k;
};

// rules: STN-62, STN-68
// expect: not-stone: loans: 'm' borrows its own 'm.data[*]', which may be destroyed before 'w', whose destructor may use it
unsigned member_order() {
  MemberOrder m{{}, {1, 2, 3}};
  m.w.s = m.data;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'x' borrows its own 'x.m.data[*]', which may be destroyed before 'w'
unsigned nested_self() {
  Outer x{};
  x.m.data = {1, 2, 3};
  x.m.w.s = x.m.data;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'o' borrows its own 'o[*].data[*]', which may be destroyed before other parts of the element
unsigned optional_self() {
  std::optional<MemberOrder> o{std::in_place};
  o->data = {1, 2, 3};
  o->w.s = o->data;
  return 0;
}

// Värdeparametern förstörs efter funktionen: självlånet kontrolleras vid utgången.
// rules: STN-62, STN-68
// expect: not-stone: loans: 'm' borrows its own 'm.data[*]', which may be destroyed before 'w'
unsigned param_self(MemberOrder m) {
  m.w.s = m.data;
  return 0;
}

// rules: STN-62, STN-68
// expect: not-stone: loans: 'w' borrows a temporary that is destroyed at the end of the full-expression
unsigned extended_temp() {
  const Watch& w = Watch{std::vector<unsigned>{1, 2, 3}};
  static_cast<void>(w);
  return 0;
}

// Också utan destruktor: referensen förlänger spanens livstid, inte vektorns.
// rules: STN-62
// expect: not-stone: loans: 'r' borrows a temporary that is destroyed at the end of the full-expression
unsigned extended_span() {
  const std::span<const unsigned>& r = std::span<const unsigned>(std::vector<unsigned>{1, 2, 3});
  return r[0];
}

// Vid ett kast förstörs d före w; CFG:n har inga livstidsslut på kastvägen.
// rules: STN-62, STN-68, STN-83
// expect: not-stone: loans: 'w' borrows 'd[*]', which is destroyed before it when the exception leaves the function
unsigned only_throw() {
  Watch w;
  std::vector<unsigned> d{1, 2, 3};
  w.s = d;
  throw std::runtime_error("x");
}

// rules: STN-62, STN-68, STN-83
// expect: not-stone: loans: 'w' borrows 'd[*]', which is destroyed before it when the exception leaves the function
unsigned throw_in_scope(const bool c) {
  Watch w;
  if (c) {
    std::vector<unsigned> d{1, 2, 3};
    w.s = d;
    throw std::runtime_error("x");
  }
  return 0;
}

// --- Godkänns ---

// rules: STN-62, STN-68
// expect: stone: assuming
unsigned member_order_ok() {
  MemberOrderOk m{{1, 2, 3}, {}};
  m.w.s = m.data;
  return 0;
}

// rules: STN-62, STN-68, STN-83
// expect: stone: assuming
unsigned throw_ok(const bool c) {
  const std::vector<unsigned> d{1, 2, 3};
  Watch w;
  w.s = d;
  if (c) throw std::runtime_error("x");
  return 0;
}

// rules: STN-62, STN-68
// expect: stone: assuming
unsigned local_order_ok() {
  std::vector<unsigned> d{1, 2, 3};
  Watch w;
  w.s = d;
  return 0;
}

// rules: STN-62, STN-68
// expect: stone: assuming
unsigned scope_ok() {
  const std::vector<unsigned> d{1, 2, 3};
  {
    Watch w;
    w.s = d;
  }
  return 0;
}

// Utan egen destruktor används lånet inte vid förstörelsen.
struct Plain {
  std::span<const unsigned> s;
};

// rules: STN-62
// expect: stone: assuming
unsigned plain_order() {
  Plain w;
  std::vector<unsigned> d{1, 2, 3};
  w.s = d;
  return 0;
}

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"local_order", [] { return static_cast<int>(local_order()); }},
    {"local_order_str", [] { return static_cast<int>(local_order_str()); }},
    {"scope_inner", [] { return static_cast<int>(scope_inner()); }},
    {"optional_watch", [] { return static_cast<int>(optional_watch()); }},
    {"owned_watch", [] { return static_cast<int>(owned_watch()); }},
    {"clear_after_store", [] { return static_cast<int>(clear_after_store()); }},
    {"param_borrows_local", [] { return static_cast<int>(param_borrows_local(Watch{})); }},
    {"temp_attach", [] { return static_cast<int>(temp_attach()); }},
    {"sink_writes_dead", [] { return static_cast<int>(sink_writes_dead()); }},
    {"local_order_ok", [] { return static_cast<int>(local_order_ok()); }},
    {"scope_ok", [] { return static_cast<int>(scope_ok()); }},
    {"plain_order", [] { return static_cast<int>(plain_order()); }},
    {"member_order", [] { return static_cast<int>(member_order()); }},
    {"nested_self", [] { return static_cast<int>(nested_self()); }},
    {"optional_self", [] { return static_cast<int>(optional_self()); }},
    {"param_self",
     [] {
       MemberOrder m{{}, {1, 2, 3}};
       return static_cast<int>(param_self(std::move(m)));
     }},
    {"extended_temp", [] { return static_cast<int>(extended_temp()); }},
    {"extended_span", [] { return static_cast<int>(extended_span() != 1u); }},
    {"only_throw",
     [] {
       try {
         static_cast<void>(only_throw());
       } catch (const std::runtime_error&) {
       }
       return 0;
     }},
    {"throw_in_scope",
     [] {
       try {
         static_cast<void>(throw_in_scope(true));
       } catch (const std::runtime_error&) {
       }
       return 0;
     }},
    {"member_order_ok", [] { return static_cast<int>(member_order_ok()); }},
    {"throw_ok",
     [] {
       try {
         static_cast<void>(throw_ok(true));
       } catch (const std::runtime_error&) {
       }
       return 0;
     }})
#endif
