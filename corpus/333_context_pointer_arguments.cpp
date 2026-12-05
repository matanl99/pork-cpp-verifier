// STN-53, STN-55, STN-166: ett pekarargument räknas som referensargumentet
// `*p` (2026-12-05). STN-161 låter body_ptr anta att g inte är s.game_; det
// bärs av att ingen anropare får ge en pekare till s.game_ tillsammans med s.
// Före rättningen var ptr_field ... call_ptr Stone och läste en spelare som
// clear() just hade frigjort.
#include <memory>
#include <string>
#include <vector>

#define LONG "a string that is long enough to live on the heap, not inline"

struct Player {
  std::string name;
  int x;
};
struct Game {
  std::vector<Player> players;
};
struct Spawner {
  Game& game_;
  // rules: STN-53
  // expect: stone: assuming
  void clear() const { game_.players.clear(); }
};

// rules: STN-53, STN-161
// expect: stone: assuming
char clear_then_read(Spawner& s, const Player& p) {
  s.clear();
  return p.name[0];
}

// rules: STN-161
// expect: stone: assuming
char body_ptr(Game* g, Spawner& s) {
  if (g == nullptr || g->players.empty()) return 0;
  return clear_then_read(s, g->players[0]);
}

// rules: STN-53
// expect: not-stone: argument '&s.game_' may refer to the same object as reference field 'Spawner::game_' of 's'
char ptr_field(Spawner& s) { return body_ptr(&s.game_, s); }
// rules: STN-53
// expect: not-stone: argument '&g' may refer to the same object as reference field 'Spawner::game_' of 's'
char ptr_arg(Game& g, Spawner& s) { return body_ptr(&g, s); }
// rules: STN-53
// expect: not-stone: argument 'g' may refer to the same object as reference field 'Spawner::game_' of 's'
char ptr_param(Game* g, Spawner& s) { return body_ptr(g, s); }
// rules: STN-53
// expect: not-stone: argument 'p' may refer to the same object as reference field 'Spawner::game_' of 's'
char ptr_local(Spawner& s) {
  Game* p = &s.game_;
  return body_ptr(p, s);
}
// rules: STN-53
// expect: not-stone: argument 'c ? &a : &s.game_' may refer to the same object as reference field
char ptr_choice(bool c, Game& a, Spawner& s) { return body_ptr(c ? &a : &s.game_, s); }

// En nollpekare är inget objekt.
// rules: STN-53
// expect: stone: assuming
char null_ptr(Spawner& s) { return body_ptr(nullptr, s); }

// --- Dispatch (STN-55) ---
struct IUse {
  // rules: STN-55
  // expect: stone
  virtual ~IUse() = default;
  virtual char by_ptr(const Game* g) = 0;
};
struct Impl final : IUse {
  Game& game_;
  // rules: STN-55
  // expect: stone: assuming
  explicit Impl(Game& g) : game_(g) {}
  // rules: STN-161
  // expect: stone: assuming
  char by_ptr(const Game* g) override {
    if (g == nullptr || g->players.empty()) return 0;
    const Player& p = g->players[0];
    game_.players.clear();
    return p.name[0];
  }
};

// rules: STN-55
// expect: not-stone: argument '&g' may refer to the same object as reference field 'Impl::game_' of the implementation
char call_ptr(IUse& u, Game& g) { return u.by_ptr(&g); }
// rules: STN-55
// expect: not-stone: argument 'g' may refer to the same object as reference field 'Impl::game_' of the implementation
char call_ptr_param(IUse& u, Game* g) { return u.by_ptr(g); }

#ifdef PORK_RUN
#include <pork/run.hpp>
PORK_RUN_CASES(
    {"ptr_field", [] { Game g{{Player{LONG, 1}}}; Spawner s{g}; return ptr_field(s) == 'a' ? 0 : 1; }},
    {"ptr_arg", [] { Game g{{Player{LONG, 1}}}; Spawner s{g}; return ptr_arg(g, s) == 'a' ? 0 : 1; }},
    {"ptr_param", [] { Game g{{Player{LONG, 1}}}; Spawner s{g}; return ptr_param(&g, s) == 'a' ? 0 : 1; }},
    {"ptr_local", [] { Game g{{Player{LONG, 1}}}; Spawner s{g}; return ptr_local(s) == 'a' ? 0 : 1; }},
    {"ptr_choice", [] { Game g{{Player{LONG, 1}}}; Spawner s{g}; return ptr_choice(false, g, s) == 'a' ? 0 : 1; }},
    {"null_ptr", [] { Game g{{Player{LONG, 1}}}; Spawner s{g}; return null_ptr(s) == 0 ? 0 : 1; }},
    {"call_ptr", [] { Game g{{Player{LONG, 1}}}; Impl i{g}; return call_ptr(i, g) == 'a' ? 0 : 1; }},
    {"call_ptr_param", [] { Game g{{Player{LONG, 1}}}; Impl i{g}; return call_ptr_param(i, &g) == 'a' ? 0 : 1; }})
#endif
