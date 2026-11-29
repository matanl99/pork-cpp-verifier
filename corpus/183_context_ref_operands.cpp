// Ett lån in i det ett referensfält når, skickat in i ett anrop som skriver
// genom referensfältet (STN-53, STN-62). Lånemodellen spärrade ändringen när
// lånet användes efter anropet, men inte när det användes i anropet: hittat i
// en elak runda mot kontextreferenser.

#include <string>
#include <vector>

#define LONG "a string that is long enough to live on the heap, not inline"

struct Player {
  std::string name;
  int x;
};
struct Game {
  std::vector<Player> players;
  std::string title;
};
struct Spawner {
  Game& game_;
  // rules: STN-53
  // expect: stone: assuming
  void clear() const { game_.players.clear(); }
  // rules: STN-53
  // expect: stone: assuming
  void rename() { game_.title = LONG LONG; }
  // rules: STN-53
  // expect: stone: assuming
  const Player& first() const { return game_.players[0]; }
  // rules: STN-53
  // expect: stone: assuming
  const std::string& title() const { return game_.title; }
};

// rules: STN-53
// expect: stone: assuming
char use_after_clear(Spawner& s, const Player& p) {
  s.clear();
  return p.name[0];
}

// rules: STN-53
// expect: stone: assuming
char use_after_rename(Spawner& s, const std::string& t) {
  s.rename();
  return t[0];
}

// rules: STN-53, STN-62
// expect: not-stone: loans: operand 'game_.players[*]' of the call to 'use_after_clear' may be changed by the call through a reference field ('game_.players')
char via_getter(Spawner& s) { return use_after_clear(s, s.first()); }

// rules: STN-53, STN-62
// expect: not-stone: loans: operand 'game_.players[*]' of the call to 'use_after_clear' may be changed by the call through a reference field ('game_.players')
char via_local(Spawner& s) {
  const Player& p = s.first();
  return use_after_clear(s, p);
}

// rules: STN-53, STN-62
// expect: not-stone: loans: operand 'game_.title' of the call to 'use_after_rename' may be changed by the call through a reference field ('game_.title')
char title_via_getter(Spawner& s) { return use_after_rename(s, s.title()); }

// Genom fältet fångade regeln redan.
// rules: STN-53
// expect: not-stone: arguments 's.game_.players[...]' (through reference field 'Spawner::game_') and 's' may refer to the same object
char via_field(Spawner& s) { return use_after_clear(s, s.game_.players[0]); }

// Ett element i en parameter som kan vara samma spel.
// rules: STN-53, STN-62
// expect: not-stone: loans: operand 'g.players[*]' of the call to 'use_after_clear' may be changed by the call through a reference field ('game_.players')
char other_game(Game& g, Spawner& s) { return use_after_clear(s, g.players[0]); }

// En kopia är oberoende.
// rules: STN-53
// expect: stone: assuming
char copied(Spawner& s) {
  Player p = s.first();
  return use_after_clear(s, p);
}

#ifdef PORK_RUN
#include <pork/run.hpp>
#define GAME                    \
  Game g{{Player{LONG, 1}}, LONG}; \
  Spawner s { g }
PORK_RUN_CASES(
    {"via_getter", [] { GAME; return via_getter(s) == 'a' ? 0 : 1; }},
    {"via_local", [] { GAME; return via_local(s) == 'a' ? 0 : 1; }},
    {"title_via_getter", [] { GAME; return title_via_getter(s) == 'a' ? 0 : 1; }},
    {"via_field", [] { GAME; return via_field(s) == 'a' ? 0 : 1; }},
    {"copied", [] { GAME; return copied(s) == 'a' ? 0 : 1; }})
#endif
